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
#include "../../tools/deck_viewer/challenge_reactions.hpp"
#include "../../tools/deck_viewer/contest_ai.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/managers.hpp"
#include "skate3/challenge/natives.hpp"
#include "skate3/challenge/retail_npcs.hpp"
#include "skate3/challenge/runtime.hpp"
#include "skate3/challenge/world_scripts.hpp"
#include <algorithm>
#include "skate3/assets/hud_leaderboard.hpp"
#include "skate3/assets/hud_dpo.hpp"
#include "skate3/assets/hud_minimap.hpp"
#include "skate3/assets/end_challenge.hpp"
#include "skate3/assets/hud_party.hpp"
#include "skate3/assets/hud_timer.hpp"
#include "skate3/missions/challenge_natives.hpp"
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
#include <tuple>
#include <unordered_map>
#include <vector>

namespace skate3::viewer::host {

class ChallengeBridge final : public challenge::Host {
public:
    // HUD2.Show*CentralMessage: the HAL key, HUD2.eMessageColour (White 0, Red 1, Green 2), HUD2.eMessageAudioHook (Default 0,
    // Fail 1, Success 2, Owned 3).
    // `args`: the values for the text's {0..} placeholders (ShowCentralMessage / ShowModifiedCentralMessage pass them one by
    // one, ShowCustomCentralMessage as one comma list).
    struct Central { std::string key; int colour{}; int audio{}; bool modified{}; std::vector<std::string> args;
                     bool stay{};    // a modified one: until it is cleared (which is a modified one without a key)
                     int team{-1}; }; // >= 0: a team's banner of this HUD2.eTeamMessageType; `colour` is the team, 0 red, 1 blue
    // FrontEnd.OpenContinueRetryDialog(won, killed) with the slots FrontEnd.SetEndChallengeOption stored (eSk8BEEndMissionOptions).
    struct EndDialog { bool won{}, killed{}; std::array<int, 4> options{}; std::string title;
                       int photos{-1};  // >= 0: FrontEnd.OpenPhotoSelection(n), the photo picker with n shots
                       bool lit{}; };   // the world behind it is blurred (lit_)
    enum class Choice { continue_, retry, quit, highlights };

    ChallengeBridge(const assets::ChallengeDb& db, const missions::Catalog& catalog, MissionHost& host, bool trace = false)
        : db_(db), catalog_(catalog), host_(host), runtime_(db), managers_(with_offline_natives(runtime_), this), world_scripts_(runtime_, db), trace_(trace) {
        managers_.set_catalog(&catalog);
        managers_.racer_position = [this](int id) -> std::optional<missions::Point> {
            if (id == 0) return host_.last_point();
            const auto rider = riders_.find(id);
            return rider == riders_.end() ? std::nullopt : std::optional(rider->second);
        };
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
        host_.set_event_player([this](const missions::PresentationEvent& event) { return present(event); });
        host_.set_shared_vars([this](std::uint64_t script) { return world_scripts_.shared(script); });
    }
    ~ChallengeBridge() override {
        host_.set_accept_hook({});
        host_.set_event_player({});
        host_.set_shared_vars({});
    }

    // The career's stored completion of a challenge (0 none, 1 Owned, 2 Killed), for Progression.GetChallengeCompletionType.
    std::function<int(std::string_view)> completion_type;
    // Discovery.SetDiscoveryStatus: an Own the Spot whose cutscene was shown (2); main.cpp loads the known ones into managers().discovery.
    std::function<void(std::string_view, int)> set_discovery_status;
    // ==== career story ==== ChallengeSpeech.PlaySkaterSpeech: the speech character (eSk8Characters) of skater `index` (0 the player)
    std::function<int(int)> skater_speech_character;
    std::function<bool(int)> teammate_is_male; // the created skater in that place of the team (1 to 4)
    bool running() const { return running_; }
    // ==== manuals connect ==== whether a manual keeps a skater's combo going while this challenge runs (the scoring's
    // manuals_are_connectors): the challenge's own rule from its start, changed by ChallengeManager.SetManualsAreConnectors. Where it
    // says no, a manual still does inside the record's ManualWalkConnectInSpotVolumes (8256C918, 8256CB60): the spots of Industrial.
    bool manuals_connect(int player = 0) const {
        if (!running_) return true;
        if (const auto own = manuals_connect_.find(player); own != manuals_connect_.end()) return own->second;
        return challenge_manuals_connect_ || std::any_of(connect_volumes_.begin(), connect_volumes_.end(), [&](std::uint64_t volume) {
            const auto in = inside_.find({player, volume});
            return in != inside_.end() && in->second;
        });
    }
    // Whether the x1.5 / x2 / x3 multiplier (and the line that comes with it) counts, for every skater (82761548): not in an Own the Spot, a photo,
    // a 1-Up or a domination; in a contest in the rounds that add up, not in those for the best single run of tricks.
    bool multiplier_active() const { return !running_ || multiplier_active_; }
    const std::array<bool, scoring::kTrickTypeCount>& trick_types() const { return trick_types_; } // ==== contests ==== the trick types that score
    const std::string& id() const { return id_; }
    std::string state() const { return activity_ ? activity_->graph.state_name() : std::string{}; }
    challenge::Runtime& runtime() { return runtime_; }
    challenge::Managers& managers() { return managers_; }
    challenge::WorldScripts& world_scripts() { return world_scripts_; } // what they put into the world is the game's to make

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
    void advance(std::uint64_t sim_ticks, float seconds, const GameplayTelemetry::Pad& pad = {}) {
        pad_ = pad;
        watch_accepts();
        call_out();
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
    // result to Abandoned). Retry: cActivityManager::RestartMainChallenge, then cMsgHUDRetry (825F1A08). Highlight Reel: the
    // graph plays it once more and opens its results again (825F13F8).
    void end_choice(Choice choice) {
        if (!running_) return;
        std::cout << "CHALLENGE_HOST end dialog: " << (choice == Choice::retry ? "Retry" : choice == Choice::quit ? "Quit" : choice == Choice::highlights ? "Highlight Reel" : "Continue") << std::endl;
        reset_results();
        if (choice == Choice::highlights) {
            runtime_.post(challenge::Message{challenge::hash32("cMsgHUDGotoHighlightReel"), {}});
        } else if (choice == Choice::retry) {
            loading_.open_loading_screen_now(); // 825F1A08: black at once, until the graph has put everyone back
            if (photo_plain_) music_triggers_.push_back({kMusicRestarted}); // 825F1AF0, 8249C488
            runtime_.restart_main();
            runtime_.post(challenge::Message{challenge::hash32("cMsgHUDRetry"), {}});
            new_attempt();
            redo_props();
            host_.graph_retry();
        } else {
            runtime_.post(challenge::Message{challenge::hash32("cMsgHUDContinue"), {}});
            music_triggers_.push_back({12}); // 825F13F8
        }
    }
    // The photo is picked, or its magazine page is answered (826181C8, 82618428): the picture dips to half black, then the photo's scene goes and the challenge goes on
    // with the page's answer. A photo without a page has none yet: its end page comes now.
    void photo_taken(std::optional<Choice> answer) {
        if (!running_ || photo_dip_ > 0) return;
        if (answer != Choice::retry) music_triggers_.push_back({12});
        loading_.loading_screen(true, false);
        photo_dip_ = 24; // 400 ms
        photo_answer_ = answer;
        lit_ = true; // 82618488
    }
    // The pause menu's Quit Challenge: cMsgAbandonChallenge (global/abandonchallenge: quit speech, `complete` as Abandoned).
    bool quit() {
        if (!running_) return false;
        std::cout << "CHALLENGE_HOST Quit Challenge: abandonchallenge" << std::endl;
        runtime_.post(challenge::Message{challenge::hash32("cMsgAbandonChallenge"), {}});
        return true;
    }
    // A challenge AI skater (slot 1..: the leader, race opponents): where it is this tick. Its trigger-volume crossings are
    // posted like the player's (TU3 tests every skater), and the race ranks it by this.
    void set_rider(int player, missions::Point position) {
        if (player > 0) riders_[player] = position;
    }
    void clear_riders() { riders_.clear(); }
    // The racer in the lead while a race is on (0 the player), the one with the follow trail (82560170 -> 82D4F470).
    std::optional<int> race_leader() const {
        if (running_ && managers_.race_active())
            for (const auto& [id, racer] : managers_.racers()) if (racer.rank == 1) return id;
        return std::nullopt;
    }

    // ---- what the game reads --------------------------------------------------------------------------------------------
    bool pinned(int player) const { return pinned_.contains(player); }           // AI.PinAI / UnpinAI (0 = the player)
    bool spawned(int player) const { return spawned_.contains(player); }         // AI.SpawnAIAtLocation / UnspawnAI
    bool path_started(int player) const { return started_.contains(player); }    // AI.StartPath
    // ==== career story ==== which of the challenge's recorded lines its AI skaters may take (AI.FilterReset 8284A598: every one;
    // AI.FilterPaths 8284A4C8: the ones a round's tRoundPaths names), and whether they swap the recorded flips for others (AI.StartPath
    // 8284A708: that record's number above 0). `serial` counts the changes.
    struct AiFilter { int serial = 0; bool every = true, swap_tricks = false; std::vector<std::string> names; };
    const AiFilter& ai_filter() const { return ai_filter_; }
    // In a race: the player's estimated time to the finish less this racer's (CalculateRubberBandingForRace 8246F0F0).
    std::optional<float> race_gap(int id) const {
        const auto& racers = managers_.racers();
        const auto me = racers.find(0), other = racers.find(id);
        if (!running_ || !managers_.race_active() || me == racers.end() || other == racers.end()) return std::nullopt;
        return me->second.estimated - other->second.estimated;
    }
    bool simulation_paused() const { return running_ && (sim_paused_ || hold_.paused); } // Pause.PauseSimulation, a presentation's PauseSim
    // ==== career story ==== what the challenge's presentation events hold until they or its end let go (research/PRESENTATION_DIRECTOR.md)
    struct Hold {
        bool paused{}, evaluate{}, fixed_in_air{}, pinned{}; // (`evaluate`: the goals are judged while the simulation is paused)
        float rate{};                                        // the game's speed in Hz, 0: as always
        std::uint32_t input_mask{};                          // what of the pad does not reach the skater
        bool minimal_score{};                                // the trick display without its score and multiplier
        bool grind_length{}, bail_time{};                    // a grind's length, a bail's time are shown however short
    };
    const Hold& hold() const { return hold_; }
    // One tick of FixSkaterInAir (8256E4F0): whether the skater is held where he is. It ends by itself once he is not in the air.
    bool fix_in_air(bool in_the_air) { return std::exchange(hold_.fixed_in_air, hold_.fixed_in_air && in_the_air); }
    // cMsgPinPlayer 0: by the graph, by an event, and from the object dropper when he leaves it (entry_exit.md 3.6).
    void unpin_player() { hold_.pinned = false; pinned_.erase(0); }
    std::vector<std::string> take_ui_sounds() { return std::exchange(ui_sounds_, {}); } // the events' SFX, by name
    std::vector<std::uint32_t> take_meters() { return std::exchange(meters_, {}); } // the events 37 / 38 (trick analyzer), 41 / 42 (manual meter): on / off
    bool pause_menu_enabled() const { return !running_ || pause_menu_; }         // Pause.Enable / DisablePauseMenuAndBackpack
    // ==== career story ==== SessionMarker.Disable / EnableSetSessionMarker and Disable / EnableUseSessionMarker (0x82D4E4E0 / 488,
    // 0x82D4E590 / 538, RECOVERED: the challenge teleport manager's per-activity overrides: while one is on the player can not set /
    // use a marker); SetSessionMarker (0x82D4E3D8: a marker at the player as he stands) and ClearSessionMarker (0x82D4E400).
    // The challenge's own record comes first (8289BA10, 8289BAE0; research/CAREER_STORY.md section 64).
    bool marker_set_allowed() const { return !running_ || (marker_rules_.set && !marker_set_blocked_); }
    bool marker_use_allowed() const { return !running_ || (marker_rules_.use && !marker_use_blocked_ && (marker_rules_.use_in_bail || !host_.wiping())); }
    // 82668BD8: the LB quick menu stays shut with the pause menu, under an OWNED / KILLED crest and while the 3-2-1-GO counts.
    bool quick_menu_allowed() const {
        return pause_menu_enabled() && !component_visible(kOwnedItHud) && !component_visible(kKilledItHud) && !(countdown() && countdown_seconds().value_or(0.f) > 0.f);
    }
    bool take_marker_set() { return std::exchange(marker_set_request_, false); }
    // AI.RepositionAI(local player, ..., repositionMarker = true): the marker goes to the challenge start once the player stands there.
    bool take_marker_spawn() { return std::exchange(marker_spawn_request_, false); }
    bool take_marker_return() { return std::exchange(marker_return_request_, false); } // Teleport.TeleportLocalPlayerToSessionMarker
    // ==== career story ==== where the graph puts the player (once per move). The game answers with player_arrived() when he stands
    // there; until then the screen stays black.
    struct PlayerMove { std::array<float, 16> at; bool on_board; };
    std::optional<PlayerMove> take_player_move() { return std::exchange(player_move_, std::nullopt); }
    bool player_moving() const { return player_moving_; }
    void player_arrived() {
        player_moving_ = false;
        if (std::exchange(marker_on_arrival_, false)) marker_spawn_request_ = true;
    }
    float fade() const { return running_ ? managers_.fade() : 0.f; } // the challenge's black screen, 0 .. 1
    // The front end's own black, over the HUD and the sign-up poster: from the accept, a Retry or a lesson's restart until the graph has everything
    // in place (its Challenge.CloseLoadingScreen).
    float loading_fade() const { return running_ ? loading_.loading_alpha() : 0.f; }
    bool dark = false; // the screen is black already when the next challenge is accepted: behind its poster, the map, a world load
    float out_of_bounds() const { return running_ ? managers_.out_of_bounds() : 0.f; } // its static outside the boundary, 0 .. 1
    bool hud_hidden() const { return running_ && managers_.hud_hidden(); }             // no HUD while it fades
    bool take_marker_clear() { return std::exchange(marker_clear_request_, false); }
    bool component_visible(int component) const { // HUD2.Show (HUD2.eHUDComponent)
        const auto it = components_.find(component);
        return it != components_.end() && it->second;
    }
    // The badge the graph has up, and the grey picture under KILLED IT (Effects.StartKilledItEffect: an Own the Spot asks for none).
    bool owned_it_shown() const { return running_ && component_visible(kOwnedItHud); }
    bool killed_it_shown() const { return running_ && component_visible(kKilledItHud); }
    bool killed_it_picture() const { return running_ && killed_it_picture_; }
    // The newest HUD group that has a component decides over it, and what a group never showed is hidden (82C0FDD0, 82C0F870, RECOVERED): the
    // names of the tricks, which are the game's own otherwise, are not seen in a Hall of Meat or a race.
    bool trick_display_hidden() const {
        const auto it = components_.find(kTrickDisplayHud);
        return it != components_.end() && !it->second;
    }
    // The round minimap (research/CAREER_STORY.md section 62): a HUD group that has it decides, else it is on but where a lesson hides it.
    bool minimap_shown() const {
        const auto it = components_.find(kMiniMapHud);
        return it != components_.end() ? it->second : host_.minimap();
    }
    // The challenge is seen from the high camera whatever the player's options say, from its start to its end (82530318, 825303A8, RECOVERED): the races.
    bool high_camera() const { return running_ && high_camera_; }
    // What is on it. In a challenge: the skater to follow (`leader`) or the opponents in their colours, and the challenge's own marks.
    std::vector<assets::MiniMapIcon> minimap_icons(const std::optional<missions::Point>& leader) const {
        const auto* mission = host_.active_mission();
        if (!running_ || !mission) return host_.minimap_icons();
        std::vector<assets::MiniMapIcon> out, marks;
        if (mission->skaters_on_map) { // 8254E540: the team's colour, else the skater's own
            auto skaters = riders_;
            if (leader) skaters[1] = *leader;
            for (const auto& [id, at] : skaters) {
                const auto team = teams_.find(id);
                const auto colour = static_cast<std::size_t>(!mission->team_challenge ? id : team != teams_.end() ? team->second : 0);
                if (colour < kColours.size()) host_.add_minimap_icon(out, "skater", at[0], at[2], kColours[colour]);
            }
        }
        for (const auto& [name, icon] : host_.event_icons())
            if (const auto* locator = catalog_.locator(*mission, name)) host_.add_minimap_icon(marks, icon, locator->matrix[12], locator->matrix[14]);
        for (const auto& [handle, mark] : map_marks_)
            if (mark.visible) host_.add_minimap_icon(marks, mark.icon, mark.x, mark.z, mark.colour);
        if (const auto most = static_cast<std::size_t>((std::max)(mission->map_marks, 0)); most && marks.size() > most) { // 8268DF68: the nearest ones
            const auto me = host_.last_point();
            const auto far_off = [&](const assets::MiniMapIcon& icon) { return std::hypot(icon.x - me[0], icon.z - me[2]); };
            std::stable_sort(marks.begin(), marks.end(), [&](const auto& a, const auto& b) { return far_off(a) < far_off(b); });
            marks.resize(most);
        }
        out.insert(out.end(), marks.begin(), marks.end());
        return out;
    }
    // A film that wants different tricks (IsTrackedUniqueTrickGroup): the ones that counted, while the graph has their column up.
    const std::vector<std::string>* film_tricks() const { return running_ && component_visible(kAbdHud) ? &film_tricks_ : nullptr; }
    bool trick_context() const { return !running_ || trick_context_; } // HUD2.ShowTrickDisplayContext: the trick display's "BIG AIR" lines
    bool take_reset_scoring() { return std::exchange(reset_scoring_, false); } // the running line is dropped
    // HUD2.ShowSkateMessage(group, letters, skate = true, local player = false) 82850F18: a skater who did not beat the score of a 1-Up gets one.
    struct Letters { int count{}; bool skate{}, local{}; };
    std::optional<Letters> take_letters() { return std::exchange(letters_, std::nullopt); }
    // ChallengeHOMManager +0x2C (82569450): a bail shows its score and a broken bone slows the camera. HOM.EnableHOMVisuals.
    bool hom_visuals() const { return running_ && hom_visuals_; }
    // The 3-2-1-GO (HUD2.StartCountdown): its ChallengeTimer and the seconds left there.
    std::optional<int> countdown() const { return running_ && component_visible(kCountdownHud) ? hud_countdown_ : std::nullopt; }
    std::optional<float> countdown_seconds() const { return seconds_of(hud_countdown_); }
    std::optional<Central> take_central() {
        if (centrals_.empty()) return std::nullopt;
        auto out = std::move(centrals_.front());
        centrals_.pop_front();
        return out;
    }
    std::optional<EndDialog> take_end_dialog() { return std::exchange(end_dialog_, std::nullopt); }
    // ==== career story ==== a win celebration's overlay OpenResultsScreen (FrontEndState_NIS::SetState 825EFFD8, id 17): the results the
    // graph has stored open over the scene, as won. Their answer ends the scene (EndChallengeOptions::OnLeave 825F1020).
    void open_scene_results() { if (running_) open_results(true, false); }
    const std::array<std::string, 2>& team_names() const { return team_names_; } // the player's team, the other one
    // Personal bests the graph stored since the last call (ChallengeStatus.SetHighScore).
    std::vector<std::pair<std::string, float>> take_high_scores() { return std::exchange(high_scores_, {}); }
    // The challenge ended through the graph's `complete` state since the last call: 1 Owned, 2 Killed, 0 Abandoned
    // (Challenge.EActivityCompletionType).
    std::optional<int> take_finished() { return std::exchange(reported_, std::nullopt); }
    // Where the challenge that is over puts the player (82D553B0); `fresh_world` there: that world is loaded anew.
    std::optional<missions::Mission::EndPlace> take_end_place() { return std::exchange(end_place_, std::nullopt); }
    bool take_fresh_world() { return std::exchange(fresh_world_, false); } // a restart: the same with the player's move back to the start (82D55548)
    // The check tool's stand-in for the player's scoring feed: the score Trick.GetCompletedSequenceScore(0) answers next.
    void test_sequence(float score) {
        last_sequence_score_ = score;
        last_sequence_grind_ = last_grind_ = score; // (a grind-distance accumulation reads the sequence's grind length)
        // the simulation's messages of a landed sequence (a contest scores the player through these, inside a spot volume)
        const float frame = static_cast<float>(runtime_.frame());
        const bool spot = activity_ && activity_->graph.name == "contest_shared" && !contest_spots_.empty();
        if (spot) runtime_.post(challenge::Message{challenge::hash32("cMsgTriggerEnterCollision"), {{"VolumeID", challenge::U64{contest_spots_.front()}}, {"PlayerID", 0.f}}});
        last_sequence_types_.fill(1);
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
        // (the contests turn it on for a skater while it is in a spot volume)
        if (n == "ChallengeManager.SetManualsAreConnectors") {
            manuals_connect_[integer(r, 1)] = r.args.empty() || boolean(r, 0);
            return;
        }
        if (n == "Discovery.SetDiscoveryStatus") {
            if (set_discovery_status) set_discovery_status(text(r, 0), integer(r, 1));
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
        if (n == "SequenceConnector.SetContestRound") { // setup_round: the round every solo run of it plays
            contest_round_ = integer(r, 0);
            const auto round = contest_round(contest_round_);
            multiplier_active_ = round && round->cumulative;
            return;
        }
        if (n == "AI.PinAI") {
            pinned_.insert(integer(r, 0));
            if (pro_run_ && pro_run_->id == integer(r, 0)) pro_run_.reset(); // end_run pins the skater whose turn it was
            return;
        }
        // The 1-Up graph only SETS the opponent's strength: which recorded path set it follows and a multiplier on its scores.
        if (n == "AI.SetPreferredAIPathSkillLevel") { ai_level_[integer(r, 0)] = integer(r, 1); return; }
        if (n == "AI.SetScoreBiasMultiplier") { ai_bias_[integer(r, 0)] = real(r, 1, 1.f); return; }
        if (n == "AI.FilterReset") { ai_filter_ = {ai_filter_.serial + 1}; return; }
        if (n == "AI.FilterPaths") { // tRoundPaths: 200 names, then 1 = every line, the number
            const auto* pointer = r.args.empty() ? nullptr : std::get_if<challenge::LightPointer>(&r.args[0]);
            if (!pointer) return;
            const auto element = runtime_.element(pointer->pointer);
            if (element.bytes.size() < 808) return;
            AiFilter filter{ai_filter_.serial + 1, word(element, 800) == 1};
            if (!filter.every) {
                filter.swap_tricks = static_cast<std::int32_t>(word(element, 804)) > 0;
                for (std::size_t k = 0; k < 200; ++k)
                    if (auto name = words(element, 4 * k); !name.empty()) filter.names.push_back(std::move(name));
            }
            ai_filter_ = std::move(filter);
            return;
        }
        if (n == "AI.UnpinAI") {
            if (integer(r, 0) == 0) unpin_player();
            else pinned_.erase(integer(r, 0));
            return;
        }
        if (n == "AI.SpawnAIAtLocation") { spawned_.insert(integer(r, 0)); started_.erase(integer(r, 0)); place_ai(r, integer(r, 0)); return; } // (his id is the slot)
        if (n == "AI.SetAIRespawnBehaviour") { contest_respawn_at_start_ = boolean(r, 0); return; } // where a contestant who fell rides on: his start slot, else his line
        if (n == "AI.ClearBehavior") { started_.erase(integer(r, 0)); return; } // 8284B070 ends his AI.StartPath; AI.RepositionAI does not: he rides on from there
        if (n == "NIS.EnterNISUsingDefinition" && presents_nis) {
            Nis nis{-1, text(r, 0)};
            nis.players = nis_players_;
            nis.skippable = boolean(r, 3);
            if (r.args.size() >= 11) nis.place = {real(r, 5), real(r, 6), real(r, 7), real(r, 8), real(r, 9), real(r, 10)};
            nis_queue_.push_back(std::move(nis));
            return;
        }
        if (n == "NIS.KillNIS" && presents_nis) return stop_scenes();
        if (n == "NIS.ResetNISPlayerIndexes") { nis_players_.clear(); return; }
        if (n == "NIS.SubmitNISPlayerIndex") { nis_players_.push_back(integer(r, 0)); return; }
        // ==== career story ==== Trigger.ResetTriggerVolumeState(volume): the volume forgets who is inside, so a skater who
        // already stands in it enters it again on the next test (contest_shared run_round calls it for every spot volume: a
        // sequence scores only after triggerentercollision set hitSpotVol, and at the Maloof park the round starts inside
        // the spot). 8283BD88 -> 82DD7EB8.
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
        // RECOVERED (0x82843C58 -> ChallengeAudioManager::PlaySkaterSpeech 82D54658): PlaySkaterSpeech(index, id, n): index 0 the
        // player (eSk8Character_Player 0), else the skater's characters_marquee eSk8Characters (+12; Unknown 0x27 without one);
        // then PlayMissionSpeech(character, id, n). E.g. the race's pass taunt (ChallengeSpeech.PlaySkaterSpeech(5, 908)); n is the 1-Ups': which letter, how
        // far ahead, how hard, as a bit of the line's parameter 3 (824AC050).
        if (n == "ChallengeSpeech.PlaySkaterSpeech") {
            const int index = integer(r, 0);
            const int character = index == 0 ? 0 : skater_speech_character ? skater_speech_character(index) : 0x27;
            speech_requests_.push_back({character, integer(r, 1), -1, 104, {0u, bit(integer(r, 2))}, speech_.type});
            return;
        }
        if (n == "ChallengeSpeech.PlayMissionSpeech") {
            // The parameters of the lines that have some (824ACBC0 the camera man's, 824AA378 the announcers'): "try again" fits every way to fail,
            // "you did it" the script's own number; the announcers say which round it is, that it is the player who leads, which team has won.
            MissionSpeech line{integer(r, 0), integer(r, 1), integer(r, 2), r.args.size() > 3 ? integer(r, 3) : 104, {}, speech_.type};
            if (line.character == 40) line.words[0] = line.id == 702 ? 4u : line.id == 705 ? static_cast<std::uint32_t>(line.param) : 0u;
            else if (line.character == 35 || line.character == 36) {
                if (line.id == 498) line.words = {reactions::leading_team(speech_facts()), bit(line.param)};
                else line.words = {bit(line.param), 0u, line.param == -100 ? 1u : 0u};
            }
            speech_requests_.push_back(line);
            if (line.id == 403) // a round begins, and one of the skaters who are there taunts the player: PlayMissionSpeech(39, 400). HOST: the challenge's own
                if (const auto [who, taunt] = one_of({spawned_.begin(), spawned_.end()}, 400); who != 39) speech_requests_.push_back({who, taunt, -1, 104, {}, speech_.type});
            return;
        }
        if (n == "ChallengeSpeech.SendContestPointsEarnedMsg") { // (id, points) 828440E0: the contest has just counted something: the announcers may praise it then
            if (integer(r, 0) == 0 && integer(r, 1) > 0) points_frame_ = runtime_.frame();
            return;
        }
        // ==== career story ==== a highlight of a reel (Managers::play_reel): the replay of its recorded frames by its scene, at the
        // definition's LocationOverride (82BCE0D8; without a direction it looks along z). It joins the cutscene queue under the reel's
        // group; the reel's wait ("reel:<id>") lasts until it has played. An anywhere photo is taken by the camera the player has put
        // down (AnywherePhotoManager), whatever the definition says.
        if (n == "HighlightReel.PlayScene") {
            Nis nis{-(1000 + integer(r, 0)), text(r, 1)};
            if (boolean(r, 2)) nis.place = {real(r, 3), real(r, 4), real(r, 5), real(r, 6), real(r, 7), real(r, 8)};
            if (host_.photographer_option() && host_.photographer()) {
                const auto& m = *host_.photographer();
                nis.scene = "photo_anywhere_located";
                nis.place = {m[12], m[13], m[14], m[8], m[9], m[10]};
            }
            if (auto& at = nis.place; at && (*at)[3] == 0.f && (*at)[4] == 0.f && (*at)[5] == 0.f) (*at)[5] = 1.f;
            nis.frames = {integer(r, 9), integer(r, 10)};
            if (trace_) std::cout << "CHALLENGE_BRIDGE reel " << integer(r, 0) << " scene " << nis.scene << " frames " << integer(r, 9) << " to " << integer(r, 10) << std::endl;
            if (presents_nis) nis_queue_.push_back(std::move(nis));
            return;
        }
        // ==== career story ==== a contest round's props hull (contest_shared setup_round / cleanup_round): the argument points at
        // a tRequiredChallengeHull element, a heap string = the missions.big group. The game switches it on / off
        // (take_hull_requests); the completion message is posted by Managers at the call.
        if (n == "ChallengeAsset.LoadAdditionalChallengeHull" || n == "ChallengeAsset.UnloadAdditionalChallengeHull") {
            const bool load = n == "ChallengeAsset.LoadAdditionalChallengeHull";
            for (const auto& arg : r.args)
                if (const auto* pointer = std::get_if<challenge::LightPointer>(&arg)) {
                    const auto element = runtime_.element(pointer->pointer);
                    if (element.bytes.size() < 4) continue;
                    auto group = words(element, 0);
                    for (auto& c : group) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (group.empty()) continue;
                    if (trace_) std::cout << "CHALLENGE_BRIDGE " << (load ? "load" : "unload") << " additional hull " << group << std::endl;
                    hull_requests_.push_back({std::move(group), load});
                }
            return;
        }
        // ==== contests ==== the people in the stands (contest_shared setup_round / cleanup_round; 8284C070, 8284C118): a tLargeCrowd names a
        // trigger volume and how dense a crowd stands in it.
        if (n == "Crowd.LoadLargeCrowd" || n == "Crowd.UnloadLargeCrowd") {
            const auto* pointer = r.args.empty() ? nullptr : std::get_if<challenge::LightPointer>(&r.args[0]);
            const auto element = pointer ? runtime_.element(pointer->pointer) : challenge::Runtime::Element{};
            const auto* mission = host_.active_mission();
            if (!mission || element.bytes.size() < 20) return;
            const auto id = std::uint64_t(word(element, 8)) << 32 | word(element, 12);
            if (n == "Crowd.UnloadLargeCrowd") std::erase_if(crowds_, [&](const auto& crowd) { return crowd.first.id == id; });
            else
                for (const auto& volume : mission->volumes)
                    if (volume.id == id && volume.supported) { crowds_.emplace_back(volume, std::bit_cast<float>(word(element, 16))); break; }
            ++crowd_changes_;
            return;
        }
        // ==== career story ==== ChallengePresentation.StartPresentation(group id, event...): each event is a
        // tChallengePresentationEvent {type, arg1, arg2, mask} (argument words into the record's string pool). The mission host's one
        // director plays the group; the graph's wait is "presentation:<id>".
        if (n == "DMO.RunDMOOperations") { prop_operations_ = true; return; } // a contest's round begins (setup_round)
        if (n == "ChallengePresentation.StartPresentation") {
            std::vector<missions::PresentationEvent> events;
            for (std::size_t i = 1; i < r.args.size(); ++i)
                if (const auto* pointer = std::get_if<challenge::LightPointer>(&r.args[i])) {
                    const auto element = runtime_.element(pointer->pointer);
                    if (element.bytes.size() < 12) continue;
                    events.push_back({word(element, 0), words(element, 4), words(element, 8)});
                }
            host_.start_presentation("presentation:" + std::to_string(integer(r, 0)), std::move(events));
            return;
        }
        if (n == "ChallengePresentation.RemoveAllPresentationGroups") {
            host_.clear_presentation();
            release();
            return;
        }
        if (n == "AI.UnspawnAI") { spawned_.erase(integer(r, 0)); started_.erase(integer(r, 0)); pinned_.erase(integer(r, 0)); return; }
        if (n == "AI.StartPath") {
            started_.insert(integer(r, 0));
            if (integer(r, 0) > 0 && activity_ && activity_->graph.name == "1up") start_pro_run(integer(r, 0));
            return;
        }
        if (n == kSelected) { // the sign-up's move (start())
            const auto at = host_.active_spawn_transform();
            if (!at) return;
            player_move_ = PlayerMove{*at, true};
            marker_on_arrival_ = false;
            player_moving_ = true;
            if (!presents_nis) player_arrived();
            return;
        }
        if (n == "AI.RepositionAI") { // ==== career story ==== (Managers::teleport): the skater is moved now
            if (integer(r, 0) != 0) return place_ai(r, integer(r, 2));
            const auto at = place(r, integer(r, 2));
            if (!at) return;
            player_move_ = PlayerMove{*at, !boolean(r, 6)};
            // The 4th argument, repositionMarker (RECOVERED, marker-on-spawn-report.md): TeleportPlayerNow 0x82D550A8 posts
            // cMsgSetSessionMarker with the place after the move: it becomes the session marker, forced and on board
            // (PlayerUI::ReceiveSetSessionMarkerMsg 0x82899E08).
            marker_on_arrival_ = boolean(r, 3);
            player_moving_ = true;
            if (!presents_nis) player_arrived();
            return;
        }
        if (n == "Teleport.TeleportLocalPlayerToSessionMarker") { marker_return_request_ = true; return; } // an anywhere challenge starts over
        if (n == "HUD2.SetActiveGroup" || n == "HUD2.SetHOMHudGroup" || n == "HUD2.SetupDistanceHUDData" || n == "HUD2.SetABDGestureVisible") return; // (a film's column never has gestures)
        if (n == "HUD2.ABDHUDClearList") { film_tricks_.clear(); return; }
        if (n == "HUD2.ABDHUDRefreshFilmTrickList") { // (Managers: the counted tricks)
            film_tricks_.clear();
            for (std::size_t i = 0; i < r.args.size(); ++i) film_tricks_.push_back(text(r, i));
            std::cout << "CHALLENGE_BRIDGE tricks that counted:";
            for (const auto& trick : film_tricks_) std::cout << ' ' << trick;
            std::cout << std::endl;
            return;
        }
        if (n == "HUD2.ShowTrickDisplayContext") { trick_context_ = boolean(r, 0); return; }
        if (n == "HUD2.ShowSkateMessage") { letters_ = Letters{integer(r, 1), r.args.size() < 3 || boolean(r, 2), boolean(r, 3)}; return; }
        // (on, player) 82844648: the player's row byte +118, one external reset of the scorer (RunPhysicsJobs 8275F6A4). An Own the Spot's
        // set-up: what was begun before the sign-up does not count there.
        if (n == "ChallengeManager.SetResetScoring") { reset_scoring_ = boolean(r, 0); return; }
        if (n == "HUD2.SetupObjectiveHUDData") { host_.set_card_group(static_cast<std::size_t>(integer(r, 0))); return; } // (Managers: the group's number)
        if (n == "HUD2.CreateGroup") {
            for (std::size_t i = 0; i < r.list.size() && static_cast<int>(i) < integer(r, 1); ++i) components_.try_emplace(static_cast<int>(r.list[i]), false);
            return;
        }
        if (n == "HUD2.ShowGroup") { // 828501E0: a contest's HUD leaves for the results of a round
            for (auto& [component, on] : components_) on = boolean(r, 1);
            return;
        }
        if (n == "HOM.EnableHOMVisuals") { hom_visuals_ = boolean(r, 0); return; }
        if (n == "HUD2.SetTrickAnalyzerEnabled") { meters_.push_back(boolean(r, 0) ? 37u : 38u); return; } // a tutorial's end puts both away
        if (n == "HUD2.SetManualMeterEnabled") { meters_.push_back(boolean(r, 0) ? 41u : 42u); return; }
        if (n == "HUD2.DeleteGroup") { components_.clear(); hud_timer_.reset(); hud_countdown_.reset(); dpo_ = {}; reset_board(); return; }
        // The DPO HUD (two boxes with a title and two numbers) and the leaderboard HUD (a value and a rank per skater).
        if (n.starts_with("HUD2.DPO")) return set_dpo(r);
        if (n == "HUD2.LeaderboardHUDReset") return reset_board();
        // LeaderboardHUDInit(group, menuType, numPlayers, teams = false) 82851018: what the rows and the teams have stays, and the variant too
        if (n == "HUD2.LeaderboardHUDInit") {
            board_type_ = integer(r, 1); board_players_ = integer(r, 2);
            board_teams_ = r.args.size() > 3 && boolean(r, 3); // ==== career story ==== a team challenge's two team rows
            return;
        }
        if (n == "HUD2.LeaderboardSetTurn") { // (name, skater, on = true, nobody else = true) 828513C8: the arrow at a 1-Up's row
            if (r.args.size() < 4 || boolean(r, 3)) for (auto& [other, entry] : board_) entry.turn = false;
            board_[integer(r, 1)].turn = r.args.size() < 3 || boolean(r, 2);
            return;
        }
        if (n == "HUD2.LeaderboardHUDSetShowPlayers") { board_show_players_ = r.args.size() < 2 || boolean(r, 1); return; } // a team race: the teams alone
        if (n.starts_with("Race.")) { // (Managers keeps the race)
            if (n == "Race.StartRaceStats") race_ticks_ = 0;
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
            if (n == "HUD2.LeaderboardHUDSetTeamScore") row.value = static_cast<float>(integer(r, 2));
            else if (n == "HUD2.LeaderboardHUDSetTeamRank") row.rank = integer(r, 2);
            else row.highlight = r.args.size() < 3 || boolean(r, 2);
            return;
        }
        if (n == "HUD2.LeaderboardHUDSetVariantString") { board_variant_ = text(r, 1); return; }
        // LeaderboardHUDSetVariantType(group, Contest.eContestType, normal): the round's type line at the bottom right of the box
        // (user play 2026-11-15: "on street contests the challenge type doesn't show up"). RECOVERED TU3 0x828519E8: the string id
        // is table[type] (normal: 0x83025D30), the jam table's ids being the same with "_JAM" (session notes tu3-natives-ui.md).
        if (n == "HUD2.LeaderboardHUDSetVariantType") {
            static constexpr std::array<const char*, 17> kTypes{"SEQUENCE", "SEQUENCE_GRAB", "SEQUENCE_GRIND", "SEQUENCE_FLIP", "SEQUENCE_FOOTPLANT",
                "SEQUENCE_HANDPLANT", "SEQUENCE_HIPPYJUMP", "GRIND_LENGTH", "SPEED", "AIR_DISTANCE", "AIR_GRAB_TIME", "AIR_HEIGHT", "AIR_SPIN",
                "AIR_TIME", "AIR_LINE", "AIR_ONLY", "GRIND_ONLY"};
            const int type = integer(r, 1);
            board_variant_.clear();
            if (type >= 0 && type < static_cast<int>(kTypes.size()))
                board_variant_ = std::string("ID_CONTEST_VARIANT_") + kTypes[static_cast<std::size_t>(type)] + (r.args.size() > 2 && !boolean(r, 2) ? "_JAM" : "");
            return;
        }
        if (n == "HUD2.LeaderboardHUDSetInt") { board_[integer(r, 1)].value = static_cast<float>(integer(r, 2)); return; }
        if (n == "HUD2.LeaderboardHUDSetFloat") { board_[integer(r, 1)].value = real(r, 2); return; }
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
        if (n == "Effects.StartKilledItEffect" || n == "Effects.StopKilledItEffect") { killed_it_picture_ = n == "Effects.StartKilledItEffect"; return; }
        if (n == "ChallengeMusic.PlayMusic") {
            music_triggers_.push_back({integer(r, 0), r.activity && r.activity->graph.name == "race_shared"});
            if (crowd_ && integer(r, 0) == 0) crowd_cues_.push_back({.kind = CrowdCue::Kind::countdown});
            return;
        }
        if (n == "Challenge.NotifyChallengeRunning") { // 82840600
            music_triggers_.push_back({11});
            if (hush_) { // 8248B918: what the camera man or an announcer is still saying ends here (StopAllSpeechOnInstance 1)
                std::erase_if(speech_requests_, [](const MissionSpeech& line) { return line.id < 5000 && (line.character == 40 || line.character == 35 || line.character == 36); });
                hushed_ = true;
            }
            return;
        }
        if (n == "ChallengeSFX.PlayChallengeSFX") { // 8248AD20: the contests' own; 3 ContestStart and 4 ContestEnd do nothing there either
            if (integer(r, 0) == 2) load_crowd();
            if (integer(r, 0) == 5) { music_triggers_.push_back({kContestUnloaded}); unload_crowd(); }
            return;
        }
        const auto pointer = [&](std::size_t i) -> const void* {
            if (i < r.args.size()) if (const auto* p = std::get_if<challenge::LightPointer>(&r.args[i])) return p->pointer;
            return nullptr; };
        const auto volume = [&](std::size_t i) -> std::uint64_t {
            if (i < r.args.size()) if (const auto* v = std::get_if<challenge::U64>(&r.args[i])) return v->value;
            return 0; };
        // A race on the round minimap: its gates (82849B78, the icon unless the graph names another), the split or the finish it ends at. The
        // last argument is the mark's handle (Managers).
        if (n.starts_with("Map.AddRace")) {
            const auto named = text(r, 1);
            if (const auto* mission = host_.active_mission())
                for (const auto& v : mission->volumes)
                    if (v.id == volume(0))
                        map_marks_[pointer(r.args.size() - 1)] = {v.center[0], v.center[2], !named.empty() ? named : n == "Map.AddRaceGate" ? "race_gate" : n == "Map.AddRaceFinish" ? "race_final" : "race_spotgate"};
            return;
        }
        // A goal's marker on it: a Domination's spot (82849DE8), white or in its owner's colour (82849F40).
        if (n == "Map.AddObjectiveVisualIndicatorToMap") {
            const auto* g = managers_.group(pointer(0));
            const auto goal = static_cast<std::size_t>(integer(r, 1)), which = static_cast<std::size_t>(integer(r, 2));
            const auto* markers = g && goal < g->objectives.size() ? runtime_.db().field(g->objectives[goal].record, "VisualIndicators") : nullptr;
            if (markers && markers->array && which < markers->array->items.size())
                if (const auto marker = marker_of({markers->array->items[which], markers->heap}); marker && !marker->line)
                    map_marks_[pointer(r.args.size() - 1)] = {marker->at[12], marker->at[14], "challenge_friendfilm_visualindicator"};
            return;
        }
        if (n == "Map.ChangeMapIconPlayerColour") {
            const auto skater = static_cast<std::size_t>(integer(r, 1));
            if (const auto mark = map_marks_.find(pointer(0)); mark != map_marks_.end()) mark->second.colour = skater < kColours.size() ? kColours[skater] : MapMark{}.colour;
            return;
        }
        if (n == "Map.RemoveRaceObject" || n == "Map.RemoveObjectiveVisualIndicatorFromMap") { map_marks_.erase(pointer(0)); return; }
        if (n == "Icon.SetVisibility") { if (const auto mark = map_marks_.find(pointer(0)); mark != map_marks_.end()) mark->second.visible = boolean(r, 1); return; }
        if (n.starts_with("VisualIndicators.")) {
            const void* group = pointer(0);
            const bool add = n == "VisualIndicators.AddIndicator", colour = n == "VisualIndicators.ChangeIndicatorColour";
            if (add || colour || n == "VisualIndicators.RemoveIndicator" || n == "VisualIndicators.ChangeRibbonIndicator") { // 82D4F720, 82D50148, 82D4F7E8, 82D50208
                const auto marker = marker_of(runtime_.element(pointer(1)));
                if (!marker) return;
                auto& up = markers_[group];
                const auto at = std::find_if(up.begin(), up.end(), [&](const Marker& m) { return m.line == marker->line && m.locator == marker->locator; });
                if (add) { if (at == up.end()) up.push_back(*marker); } // (a place has one marker in a group: the first stays)
                else if (at == up.end()) return;
                else if (n == "VisualIndicators.RemoveIndicator") up.erase(at);
                else if (const auto key = volume(2)) (colour ? at->colour : at->ribbon) = key;
                return;
            }
            if (n == "VisualIndicators.AddTriggerIndicator") { if (const auto id = volume(1)) trigger_indicators_[id] = {group, integer(r, 2)}; return; }
            if (n == "VisualIndicators.RemoveTriggerIndicator") { trigger_indicators_.erase(volume(1)); return; }
            if (n == "VisualIndicators.RemoveByType") {
                const int type = integer(r, 1);
                if (type != 0) std::erase_if(trigger_indicators_, [&](const auto& t) { return t.second.group == group && t.second.mode == type; });
                return;
            }
            if (n == "VisualIndicators.DeleteGroup" || n == "VisualIndicators.ClearAllIndicators") {
                markers_.erase(group);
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
            const bool custom = n == "HUD2.ShowCustomCentralMessage";
            Central message{text(r, 0), integer(r, 1), integer(r, custom ? 3 : 6), false, custom ? comma_list(shown(r, 2)) : message_args(r, 2)};
            centrals_.push_back(std::move(message));
            return;
        }
        // RECOVERED (0x82850AF0 / 0x82850C58): (key, team, HUD2.eTeamMessageType, s1..s4 | a comma list, audio hook), the banner of the
        // red (0) or the blue (1) team. The team contests pass the local team's name as s1 ("You are on {0:s}"); it is nil when the
        // graph's Teams table has no name yet, then the name the host knows for that team stands in (INFERRED).
        if (n == "HUD2.ShowTeamCentralMessage" || n == "HUD2.ShowCustomTeamCentralMessage") {
            const bool custom = n == "HUD2.ShowCustomTeamCentralMessage";
            Central message{text(r, 0), integer(r, 1) == 0 ? 0 : 1, integer(r, custom ? 4 : 7), false, custom ? comma_list(shown(r, 3)) : message_args(r, 3)};
            message.team = integer(r, 2);
            for (auto& arg : message.args) if (arg.starts_with('#')) arg.erase(0, 1); // (a '#' literal name)
            if (message.args.empty()) {
                const auto& name = team_names_[static_cast<std::size_t>(message.colour)];
                message.args.push_back(!name.empty() ? name : message.colour == 0 && !team_name.empty() ? team_name : " "); // (never the raw {0:s})
            }
            centrals_.push_back(std::move(message));
            return;
        }
        if (n == "HUD2.ShowModifiedCentralMessage" || n == "HUD2.ShowModifiedCustomCentralMessage") {
            const bool custom = n == "HUD2.ShowModifiedCustomCentralMessage";
            Central message{text(r, 0), integer(r, 1), 0, true, custom ? comma_list(shown(r, 2)) : message_args(r, 2)};
            message.stay = !custom && boolean(r, 6);
            if (message.key.empty()) return;
            last_modified_ = message.key;
            centrals_.push_back(std::move(message));
            return;
        }
        if (n == "HUD2.ClearModifiedCentralMessage") { last_modified_.clear(); centrals_.push_back({{}, 0, 0, true, {}}); return; }
        if (n == "HUD2.ShowChallengeFailedMessage") return; // (0x82850E28 sends the movie SetState 7, a state it does not have: nothing to see in TU3)
        if (n == "FrontEnd.OpenContinueRetryDialog") return open_results(boolean(r, 0), boolean(r, 1));
        if (n == "Progression.LockForPresentation") { lit_ = lit_ || r.args.empty() || boolean(r, 0); return; } // 82838708 (true when left out)
        if (n == "Progression.UnlockFromPresentation") { lit_ = false; return; }
        if (n == "FrontEnd.OpenPhotoSelection") { // (count): the photo challenges' result screen (pick a shot; Continue / Retry as stored)
            // The picker (challenge/photoselect) carries the graph's slots: A = slot 0 (Continue), B = slot 1 (Retry).
            EndDialog dialog;
            dialog.photos = integer(r, 0);
            dialog.won = won_presented_;
            dialog.killed = killed_presented_;
            dialog.options = active_results().options;
            dialog.title = active_results().title;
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
        if (n == "FrontEnd.Results_SetActiveResultsMenu") { results_round_active_ = integer(r, 0) == 1; active_results() = ResultsBlock{}; return; }
        if (n.starts_with("FrontEnd.Results_")) {
            auto& block = active_results();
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
            const auto slot_of = [&](std::size_t argument) { return static_cast<std::size_t>(std::clamp(integer(r, argument), 0, 11)); };
            if (n == "FrontEnd.Results_SetSecondLBPlayerTime") { block.second[slot_of(0)].time = real(r, 1); return; }
            if (n == "FrontEnd.Results_SetNumPlayers") block.players = integer(r, 0);
            else if (n == "FrontEnd.Results_SetMainTitle") block.title = text(r, 0);
            else if (n == "FrontEnd.Results_SetResultsMenuType") block.menu_type = integer(r, 0);
            else if (n == "FrontEnd.Results_SetColTitle") { const auto column = static_cast<std::size_t>(std::clamp(integer(r, 0), 0, 8)); if (block.columns.size() <= column) block.columns.resize(column + 1); block.columns[column] = text(r, 1); }
            else if (n == "FrontEnd.Results_SetPlayerData") { // (player, place, score = 0, float = 0, bonus = 0, row = player, arg7 = 0): the row slot is `row`
                const int player = integer(r, 0);
                auto& row = block.rows[slot_of(r.args.size() > 5 ? 5 : 0)];
                row.set = true; row.player = player; row.place = integer(r, 1);
                row.score = r.args.size() > 2 ? integer(r, 2) : 0;
                row.number = r.args.size() > 3 ? real(r, 3) : 0.f;
                row.extra = r.args.size() > 6 ? integer(r, 6) : 0; // (a team row: the team's rounds won)
                if (player == 0) block.self_rank = row.place;
            }
            else if (n == "FrontEnd.Results_SetPlayerStatus") block.rows[slot_of(0)].status = text(r, 1); // 82855030, 828550A0: the row, not the player
            else if (n == "FrontEnd.Results_SetPlayerTime") block.rows[slot_of(0)].time = real(r, 1);
            return;
        }
        if (n == "FrontEnd.SetEndChallengeOption") { active_results().options[static_cast<std::size_t>(std::clamp(integer(r, 0), 0, 3))] = integer(r, 1); return; } // (slot, eSk8BEEndMissionOptions) 82855548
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
        if (n == "Challenge.OpenLoadingScreen") { loading_.loading_screen(true, boolean(r, 0)); return; }
        if (n == "Challenge.CloseLoadingScreen") { loading_.loading_screen(false, false); return; }
        if (n == "Objectives.PresentationGroup") { // (objective, source, then type, arg1, arg2 per event): what an objective started
            std::vector<missions::PresentationEvent> events;
            for (std::size_t at = 2; at + 2 < r.args.size(); at += 3) events.push_back({static_cast<std::uint32_t>(integer(r, at)), text(r, at + 1), text(r, at + 2)});
            host_.start_presentation(text(r, 0) + " " + text(r, 1), std::move(events));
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
        if (r.name == "AI.SkaterDistanceFromLocation") {
            const auto* mission = host_.active_mission();
            const auto* place = mission ? catalog_.locator(*mission, text(r, 1)) : nullptr;
            if (!place || integer(r, 0) != 0) return std::nullopt;
            const auto at = host_.last_point();
            return challenge::Value{std::hypot(place->matrix[12] - at[0], place->matrix[13] - at[1], place->matrix[14] - at[2])};
        }
        if (r.name == "ChallengeReplay.GetLastFrameNumberWritten") return challenge::Value{static_cast<float>(last_frame())};
        if (r.name == "NIS.Skipped") return challenge::Value{false};
        if (r.name == "NIS.GetPhotoNISCount") return challenge::Value{static_cast<float>(photo_shots ? photo_shots(text(r, 0)) : 0)};
        // ==== career story ==== team challenges: the save's team name; a skater's team (1 | 2); a string id's text as the
        // scripts expect it from Localize.ConvertText(key) with no format arguments ('#' + the text: they strip the '#')
        if (r.name == "Progression.GetTeamName" && !team_name.empty()) return challenge::Value{team_name};
        if (r.name == "Online.GetTeam")
            if (const auto it = teams_.find(integer(r, 0)); it != teams_.end()) return challenge::Value{static_cast<float>(it->second + 1)};
        if (r.name == "Localize.ConvertText" && r.args.size() == 1 && localize)
            if (const auto words = localize(text(r, 0))) return challenge::Value{"#" + *words};
        // Progression.GetChallengeCompletionType(self): the stored completion of the running challenge (Challenge.EActivityCompletionType:
        // 0 not completed, 1 Owned, 2 Killed); a replay of an Owned challenge then targets its Kill It objectives.
        if (r.name == "Progression.GetChallengeCompletionType") return challenge::Value{static_cast<float>(completion_type ? completion_type(id_) : 0)};
        if (r.name == "Trick.GetCompletedSequenceScore") {
            const int skater = integer(r, 0);
            if (skater <= 0) return challenge::Value{last_sequence_score_};
            const auto it = ai_sequence_score_.find(skater);
            return challenge::Value{it == ai_sequence_score_.end() ? 0.f : it->second};
        }
        if (r.name == "Trick.IsWipingOut") return challenge::Value{integer(r, 0) == 0 && host_.wiping()}; // 8283CB38 (a Hall of Meat's time is up: a bail ends at the start)
        if (r.name == "Trick.GetHOMScore") return challenge::Value{integer(r, 0) == 0 ? bail_score_ : 0.f}; // 8283DDE0
        if (r.name == "Trick.GetCompletedSequenceGrindDistance") return challenge::Value{last_sequence_grind_};
        if (r.name == "Random.Value" && random_) return challenge::Value{static_cast<float>((*random_)())};
        // Trick.GetNumTrickType(id, Trick.eTrickType) 8283C938: how many tricks of that type the skater's last ended sequence holds
        // (the contest's grind / grab rounds zero a sequence without one). A model contestant's sequence is of the round's type.
        if (r.name == "Trick.GetNumTrickType") {
            const int skater = integer(r, 0);
            const auto type = static_cast<std::size_t>(integer(r, 1));
            if (const auto own = ai_types_.find(skater); own != ai_types_.end()) return challenge::Value{type < own->second.size() ? static_cast<float>(own->second[type]) : 0.f};
            if (skater > 0) return challenge::Value{contest_ai_.contains(skater) ? 1.f : 0.f};
            return challenge::Value{type < last_sequence_types_.size() ? static_cast<float>(last_sequence_types_[type]) : 0.f};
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
            if (skater <= 0) return challenge::Value{last_air_distance_};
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
        if (r.name == "Challenge.IsReplayingChallenge") return challenge::Value{host_.replay_type().has_value()};
        if (r.name == "Progression.GetDesiredReplayType") return challenge::Value{static_cast<float>(host_.replay_type().value_or(0))};
        if (r.name == "ChallengeAsset.IsChallengeAssetLoadComplete") return std::nullopt; // the native's own answer with nothing there (true)
        if (unanswered_.insert(r.name).second) std::cout << "CHALLENGE_HOST not answered: " << r.name << std::endl;
        return std::nullopt;
    }

    // ==== cutscenes ==== a challenge graph's cutscene (NIS.EnterNISUsingDefinition: the scene name of its
    // tNISPlaybackDefinition). With `presents_nis` (the game) the request is handed over (take_nis_request) and the graph's
    // wait ("nis") lasts until nis_finished(); without (the headless tools) it finishes at once.
    // The running contest round's Contest.eRunType (3 TimedRunSingle / 4 TimedRunMulti: the run must reach its end volume).
    int contest_run_type() const { return contest_run_type_; }
    bool presents_nis = false;
    // Who waits for it (a presentation event's ticket 1.., -1 the graph, a reel's -(1000 + id)), the scene, its LocationOverride (position
    // x y z, direction x y z) when it has one, and the recorded frames, first and last, when it is a replay. `players`: the skaters the
    // graph submitted for it (0 the player, -1 nobody): the scene's k-th cast entry, when it is a `dynamic` one, is the k-th of them.
    struct Nis { int who{}; std::string scene; std::optional<std::array<float, 6>> place{}; std::optional<std::array<int, 2>> frames{}; std::vector<int> players{}; bool skippable = true; };
    // The game's recording: the number of its last frame (60 a second). Without it (the headless tools) the challenge's own frame.
    std::function<int()> last_recorded_frame;
    // The recorded frames a replay of the challenge still shows: every highlight's and those of the scenes in line.
    std::vector<std::array<int, 2>> pinned_frames() const {
        auto out = managers_.pinned_frames();
        for (const auto& nis : nis_queue_) if (nis.frames) out.push_back(*nis.frames);
        return out;
    }
    // ==== career story ==== which of the challenge's competitors AI skater `id` is: id - 1, except in a team challenge, where they
    // are the opposing team in id order and the player's teammates are not among them (nullopt).
    std::optional<int> competitor_index(int id) const {
        if (id <= 0) return std::nullopt;
        if (!teams_.contains(id)) return id - 1;
        if (teammate_index(id)) return std::nullopt;
        int before = 0;
        for (const auto& [other, team] : teams_)
            if (other > 0 && other < id && !teammate_index(other)) ++before;
        return before;
    }
    // ==== mission characters ==== who AI skater `id` is: the name of his ai_characters record. RECOVERED (TU3 8256D970, set up by
    // cChallengeAIManager 82566740): the opponents are the challenge's Competitors, in random order unless it is a team challenge or
    // its Bool Hash_DE4FA13F38FB5D7D is false (follow the leader); in a Goofy vs Regular challenge both teams have a list of their
    // own and the player's team mates come from the one of the player's stance (side_mate). nullopt: one of the
    // player's own team mates (his Skate team's skater), or nobody.
    std::optional<std::string> ai_character(int id) const {
        const auto mate = teammate_index(id);
        const auto entry = goofy_vs_regular_ && mate ? std::optional(side_mate(*mate)) : competitor_index(id);
        if (!entry || !activity_) return std::nullopt;
        const auto list = !goofy_vs_regular_ ? assets::attrib_hash64("Competitors")
                          : mate.has_value() == player_regular ? challenge::kRegularTeam : challenge::kGoofyTeam;
        const auto names = challenge::competitor_names(db_, activity_->records.global_data, list);
        auto at = static_cast<std::size_t>(*entry);
        if (at < competitor_order_.size()) at = competitor_order_[at];
        return at < names.size() && !names[at].empty() ? std::optional(names[at]) : std::nullopt;
    }
    // ... and which two of the three of that list ride along as the player's team mates 0 and 1 (8256D4F0): drawn anew after every run, so
    // that the posters can name them before it.
    int side_mate(int place) const { return side_mates[place > 0 ? 1u : 0u]; }
    static std::array<int, 2> draw_side_mates() {
        const int out = static_cast<int>(std::random_device{}() % 3u);
        return {(out + 1) % 3, (out + 2) % 3};
    }
    inline static std::array<int, 2> side_mates = draw_side_mates();
    // Whether an ai_characters record has that name; without one TU3 has key 0 for the slot (82566DF0), loads no character for it
    // (82567B28) and binds none to the skater it spawns (8245D6D0). That such a skater is not seen is INFERRED.
    bool character_exists(const std::string& record) const {
        if (ai_records_.empty()) ai_records_ = challenge::ai_characters(db_);
        return ai_records_.contains(record);
    }
    bool player_regular = true; // the local skater's natural stance (the game sets it before a challenge starts)
    // The additional hulls the graph asked to load (true) / unload (false) since the last call, in order.
    std::vector<std::pair<std::string, bool>> take_hull_requests() { return std::exchange(hull_requests_, {}); }
    // ==== contests ==== the crowds in the stands now: a trigger volume and the density in it; the count goes up at every change.
    const std::vector<std::pair<missions::Volume, float>>& crowds() const { return crowds_; }
    int crowd_changes() const { return crowd_changes_; }
    // ==== career story ==== the challenge's prop operations are due again: the graph's DMO.RunDMOOperations, a restart that redoes them.
    bool take_prop_operations() { return std::exchange(prop_operations_, false); }
    std::function<void(std::uint64_t volume)> clear_props; // the event ClearDMOsWithinVolume (8255F3A0): the props in that trigger volume go
    std::optional<Nis> take_nis_request() { // the next queued cutscene, once the one before it is done
        if (nis_playing_ || nis_queue_.empty()) return std::nullopt;
        nis_playing_ = true;
        nis_kill_ = false; // (a KillNIS from before this scene is not meant for it)
        return nis_queue_.front();
    }
    void nis_finished(bool skipped = false) {
        nis_playing_ = false;
        if (nis_queue_.empty()) return;
        const int who = nis_queue_.front().who;
        nis_queue_.pop_front();
        if (who > -1000) return;
        reels_played_.insert(-who - 1000);
        if (skipped) std::erase_if(nis_queue_, [&](const Nis& nis) { return nis.who == who; }); // a skipped highlight ends its reel (82BCDFC0)
    }
    // The number of PhotoShot marks of a scene's take (NIS.GetPhotoNISCount); set by the game (it reads scene.big).
    std::function<int(const std::string& scene)> photo_shots;
    bool take_nis_kill() { return std::exchange(nis_kill_, false); }
    bool finished(std::string_view what) override {
        if (what == "teleport:0") return !player_moving_;
        if (what.starts_with("presentation:")) return !host_.presenting(what);
        if (presents_nis) { // a wait ends when no cutscene of it is queued or playing
            if (what == "nis") return !nis_waiting(-1);
            if (what.starts_with("reel:")) { // a reel whose scenes the game plays (HighlightReel.PlayScene); one without is finished at once
                const int reel = std::atoi(std::string(what.substr(5)).c_str());
                if (nis_waiting(-(1000 + reel))) return false;
                if (reels_played_.contains(reel)) return true;
            }
        }
        // What the game does not present (cutscenes without it, a reel without scenes) is finished at once.
        if ((what == "nis" || what.starts_with("reel:")) && skipped_.insert(std::string(what.substr(0, what.find(':')))).second)
            std::cout << "CHALLENGE_HOST not presented, finished at once: " << what.substr(0, what.find(':')) << std::endl;
        return true;
    }

private:
    static constexpr float kStep = 1.f / 60.f;
    static constexpr const char* kSelected = "TeleportManager.OnChallengeSelect";
    static constexpr int kDpoHud = 15, kLeaderboardHud = 10, kTrickDisplayHud = 8, kAbdHud = 14;
    static constexpr int kTimerHud = 0, kDistanceMeter = 3, kCountdownHud = 4, kObjectiveHud = 5, kMiniMapHud = 6, kOwnedItHud = 24, kKilledItHud = 25; // HUD2.eHUDComponent

    const assets::ChallengeDb& db_;
    const missions::Catalog& catalog_;
    MissionHost& host_;
    challenge::Runtime runtime_;
    challenge::Managers managers_;
    challenge::WorldScripts world_scripts_;
    bool trace_{};

    bool running_{};
    bool challenge_manuals_connect_ = true;  // ==== manuals connect ==== every skater's row byte +0x74 at the challenge's start
    std::map<int, bool> manuals_connect_;    // ... and what the graph has made of it
    std::vector<std::uint64_t> connect_volumes_; // the trigger volumes in which manuals connect whatever the rule says
    bool multiplier_active_ = true;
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
    AiFilter ai_filter_;
    std::map<int, bool> components_;
    bool killed_it_picture_{};
    std::vector<std::string> film_tricks_;
    bool trick_context_ = true, reset_scoring_ = false;
    std::optional<Letters> letters_;
    bool hom_visuals_{};
    float bail_score_{}; // the last bail's
    std::optional<int> hud_timer_, hud_countdown_;
    std::deque<Central> centrals_;
    std::vector<std::pair<std::string, float>> high_scores_;
    std::optional<EndDialog> end_dialog_;
    std::string last_modified_;
    bool sim_paused_{}, pause_menu_{true}, won_presented_{}, killed_presented_{}, lost_reported_{}, was_wiping_{};
    bool lit_{};                          // the front end's blur without the darkening (+462): every script asks for it before its end page, but a contest's round
                                          // results do not (contest_shared/results_screen): there the world stands still and sharp
    int photo_dip_{};                     // photo_taken: the ticks left
    std::optional<Choice> photo_answer_;
    bool photo_plain_{};                  // the end page that is up is a photo's that has no magazine page
    std::map<std::pair<int, std::uint64_t>, bool> inside_; // (skater, volume): inside the challenge's trigger volumes
    int camera_skater_{};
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
    std::map<int, contest_ai::Contestant> contestants_; // ==== contests ==== who rides in the running round, and what it scores
    std::map<int, std::array<std::int8_t, scoring::kTrickTypeCount>> ai_types_; // Trick.GetNumTrickType of his last sequence
    bool contest_respawn_at_start_{};
    std::optional<std::mt19937> random_;
    std::array<bool, scoring::kTrickTypeCount> trick_types_ = scoring::FrameInput{}.trick_type_enabled; // all
    std::vector<std::uint64_t> contest_spots_;
    std::string contest_state_;
    int contest_round_{}, contest_run_type_{};
    float last_air_height_{}, last_air_distance_{};
    std::array<std::int8_t, 14> last_sequence_types_{}; // per Trick.eTrickType
    std::deque<Nis> nis_queue_; // the first one is on show while `nis_playing_`
    std::vector<int> nis_players_; // NIS.SubmitNISPlayerIndex: the skaters for the next cutscene, in order
    int nis_ticket_ = 0;
    Hold hold_;
    std::vector<std::string> ui_sounds_;
    std::vector<std::uint32_t> meters_;
    GameplayTelemetry::Pad pad_; // as it is now, also while the simulation stands
    bool nis_playing_ = false, nis_kill_ = false;
    assets::DpoHudModel dpo_;
    struct BoardEntry { float value{}; int rank{}; bool timed{}, turn{}; }; // (`timed`: the value of a race is a finish time, not a gap)
    std::map<int, BoardEntry> board_;
    struct ResultsRow { bool set = false; int player = 0, place = 0, score = 0, extra = 0; float number = 0.f, time = 0.f; std::string status; };
    struct ResultsBlock { int players = 0, menu_type = 5, self_rank = 0; std::string title; std::vector<std::string> columns; std::array<ResultsRow, 12> rows;
                          int second_players = 0; std::array<ResultsRow, 12> second; // (second: Results_SetSecondLB*, the other team's members)
                          std::array<int, 4> options{10, 11, 12, 12}; }; // the buttons: Continue_Retry, Retry_Quit until a script sets them
    bool results_is_final_ = true; // Results_SetIsFinalResults; true until a script says otherwise (825ECD18): a team race never does
    ResultsBlock results_final_, results_round_;
    bool results_round_active_ = false;
    ResultsBlock& active_results() { return results_round_active_ ? results_round_ : results_final_; }
    void reset_results() { results_final_ = results_round_ = {}; results_round_active_ = false; results_is_final_ = true; } // when their page closes: EndChallengeOptions::OnLeave 825F1020, 825ECD18
    int board_type_ = 14, board_players_ = 0; // HUD2.eLeaderboardHUDMenuType (14 = undefined), LeaderboardHUDInit's player count
    bool board_show_players_ = true;
    int race_ticks_ = 0; // since the race's rows were last written
    std::string board_variant_;
    std::vector<std::pair<std::string, bool>> hull_requests_; // (group, load) in call order
    std::vector<std::pair<missions::Volume, float>> crowds_;
    int crowd_changes_ = 0;
    bool prop_operations_ = false;
public:
    struct AiTeleport { int id{}; std::array<float, 16> at{}; }; // AI.SpawnAIAtLocation / RepositionAI: he stands there until AI.StartPath
    std::vector<AiTeleport> take_ai_teleports() { return std::exchange(ai_teleports_, {}); }
    // ==== career story ==== VisualIndicators the graph keeps in its groups (RECOVERED natives: AddIndicator 0x82D500A8 group,
    // tVisualIndicator; AddTriggerIndicator 0x82D50418 group, volume id, mode (eChallengeIndicators: a race gate 2, the finish 4),
    // ribbon record; RemoveTriggerIndicator 0x82D504E0; RemoveByType 0x82D50678 (every member of that type); DeleteGroup).
    // One marker: a line of the challenge's arena (its spline's guid), or a ribbon_indicator in a ribbon_spline_colour at a locator.
    struct Marker { std::uint64_t line{}, ribbon{}, colour{}; std::string locator; std::array<float, 16> at{}; };
    std::vector<Marker> markers() const {
        std::vector<Marker> out;
        for (const auto& [group, up] : markers_) out.insert(out.end(), up.begin(), up.end());
        return out;
    }
    // ==== career story ==== ChallengeMusic.PlayMusic(self, trigger) (0x82845670 -> AudioInterface vtbl[13]: Lua TriggerMissionMusic
    // 8248B198): eSk8MissionMusicTrigger 0 Countdown, 1 Start, 2 HalfWay, 3 ThreeQuarters, 4 StraightAway, 5 Abort, 6 AlmostOver,
    // 7 Over, 8 Win, 9 Lose, 10 JumpShort. Only contest_shared and race_shared call it (graph-natives.tsv); `race`: the calling graph is
    // race_shared (RaceTrigger on the game project), else a contest's song (ChallengeTrigger on the ipod project). The game's own two: 11
    // ChallengeRunning, whenever a run begins (NotifyChallengeRunning), and 12 StopChallengeMusic, the end page's Continue or Quit.
    static constexpr int kMusicRestarted = -1; // the pause menu's Restart, where it ends the song, and the Retry of a photo that is no magazine cover
    static constexpr int kContestUnloaded = -2; // a contest is over for good (ChallengeSFX ContestUnload in its last state): the world's music again
    struct MusicTrigger { int trigger{}; bool race{}; };
    std::vector<MusicTrigger> take_music_triggers() { return std::exchange(music_triggers_, {}); }
    // ==== contests ==== what a contest's crowd (crowd_audio.hpp, CONTESTS.md 8) has to know: ContestLoad with the challenge's tuning, banks and the game
    // states of its first scene and round, a round's countdown, the pause menu's Restart, ContestUnload, and what another skater scores.
    struct CrowdCue {
        enum class Kind : std::uint8_t { load, countdown, restart, unload, points } kind{};
        std::uint64_t tuning{};
        std::vector<int> banks{};
        std::optional<std::uint32_t> scene_state{};
        std::uint32_t round_state{};
        int points{};
    };
    std::vector<CrowdCue> take_crowd_cues() { return std::exchange(crowd_cues_, {}); }
    // What plays while the challenge runs (MusicSystem::mission_music, CAREER_STORY.md 69): the record's music type, whether it is a photo, and
    // whether a Restart in the pause menu brings another song (the Skate School's lessons).
    struct Music { int kind{}; bool photo{}, restarts{}; };
    // ==== career story ==== what the mixer has to know of the running challenge (AudioSystem +892, +1044, +1054, +1060; story_mix.hpp): its type (55 none), whether the announcers have a big
    // park to fill, whether it is one of the Maloof park's, and how a lesson holds the time (0 it runs, 1 slowed, 2 frozen, 3 paused); +1056: whether its reels
    // sound as through a film camera.
    struct Sound { int type = 55; bool big_park = false, maloof = false; int lesson_time = 0; bool film_camera = false; };
    const Sound& sound() const { return sound_; }
    Music music() const { return running_ ? music_ : Music{}; }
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
        const auto* heats = activity_ && activity_->records.local_data ? db_.field(activity_->records.local_data, "RaceHeats") : nullptr;
        const auto* mission = host_.active_mission();
        if (!heats || !heats->array || !mission) return out;
        const auto all = db_.follow_all(activity_->records.local_data, *heats);
        const auto heat = all.empty() ? assets::ChallengeDb::Ref{} : all.front(); // (every race has one)
        const auto* legs = heat ? db_.field(heat, "Legs") : nullptr;
        if (!legs || !legs->array) return out;
        for (const auto& leg : db_.follow_all(heat, *legs)) {
            out.emplace_back();
            const auto* list = leg ? db_.field(leg, field) : nullptr;
            if (!list || !list->array) continue;
            const auto add = [&](std::span<const std::uint8_t> raw) { // a tTriggerVolumeInstanceID: the id at +8
                std::uint64_t id = 0;
                for (std::size_t i = 8; i < 16 && i < raw.size(); ++i) id = id << 8 | raw[i];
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
    // ==== contests ==== the scorer's data for contest_ai.hpp. Unset, or no recorded line for the round: the contestants' points
    // come from the score model (start_contest_ai).
    const RetailScoring* contest_scoring = nullptr;
    // The game's draws differ from session to session (TU3's one generator runs with the game); the headless checks stay repeatable.
    void seed(std::uint32_t value) { random_.emplace(value); pro_seed_ = value; }
    bool rider_grabs(int id) const { return contest_profile(id).grabs; } // whether AI skater `id` does grabs, finger flips and bonelesses
    // A challenge rider is on its way (the living world's rider_judge: it has come to a node of its line, else it has ridden for `dt`):
    // in a round where everybody skates at once, and in its own run of a 1-Up, it scores what it lands. There and in a race what it does not
    // land throws it off its board.
    void judge_rider(int id, challenge_rider::Rider& track, bool at_node, float dt) {
        const bool contest = contest_state_ == "run_round" && contest_run_type_ != 1 && contest_run_type_ != 2, turn = pro_run_ && pro_run_->id == id;
        const bool race = running_ && managers_.race_active();
        if (!contest_scoring || (!contest && !turn && !race) || pinned_.contains(id) || (!track.on() && !track.down())) return;
        auto it = contestants_.find(id);
        if (it == contestants_.end()) {
            pro_seed_ = pro_seed_ * 1664525u + 1013904223u;
            it = contestants_.try_emplace(id, *contest_scoring, contest_profile(id), pro_seed_).first;
            contest_ai_.erase(id); // (his score model)
            if (turn) pro_run_->landings.clear();
        }
        if (!track.down()) {
            if (down_.erase(id)) runtime_.post(challenge::Message{challenge::hash32("cMsgWipeoutOver"), {{"PlayerID", static_cast<float>(id)}}});
        } else if (down_.insert(id).second) { // 82DF0878 tells of everybody's fall: a 1-Up's run is over with it
            runtime_.post(challenge::Message{challenge::hash32("cMsgWipeout"), {{"PlayerID", static_cast<float>(id)}, {"IsAPhysicsTeleport", false}}});
            const auto rider = riders_.find(id);
            const auto me = host_.last_point();
            fallen_ = {id, rider == riders_.end() ? 1e9f : std::hypot(rider->second[0] - me[0], rider->second[1] - me[1], rider->second[2] - me[2])};
        }
        if (at_node) it->second.passed(track);
        else it->second.ride(track, dt, {trick_types_, manuals_connect(id), multiplier_active_, contest_respawn_at_start_, race}, [&](const contest_ai::Event& e) { contest_event(id, e); });
    }
    // The player and it have run into one another: it goes down as well.
    void hit_rider(int id) { if (const auto it = contestants_.find(id); it != contestants_.end() && !pinned_.contains(id)) it->second.knock(); }
    // The first spot volume of the running round (null: it has none, everywhere inside its boundary counts).
    const missions::Volume* contest_spot() const {
        if (const auto* mission = host_.active_mission(); mission && !contest_spots_.empty())
            for (const auto& volume : mission->volumes)
                if (volume.supported && volume.id == contest_spots_.front()) return &volume;
        return nullptr;
    }
    int camera_skater() const { return camera_skater_; } // the skater the challenge's camera follows (0: the local player)
    // AudioSystem::PlayMissionSpeech requests, in call order. host: the challenge's HostCharacter; words: the event's parameters 2 to 5; type: the challenge's,
    // 55 none; own: no script asked for it (challenge_reactions.hpp); scene: the cutscene on show did.
    struct MissionSpeech { int character{}, id{}, param{}, host{104}; std::array<std::uint32_t, 4> words{}; int type{55}; bool own{}, scene{}; };
    void say(int character, int id) { speech_requests_.push_back({character, id, 0, 104}); } // a line of the game's own, no challenge's
    // ==== career story ==== who says what when a cutscene's take asks for it (82482E28): line 7257, which every team introduction has, stands for the
    // challenge's own (or none: 0), and the speaker 0 for its host.
    std::pair<int, int> scene_line(int character, int id) const {
        if (character == 0 && id == 7257) id = intro_line_;
        return {character == 0 && speech_.host != 104 ? speech_.host : character, id};
    }
    // Line `id` by one of these skaters, 39 when none of them can speak: three times in four a pro where a street voice could too (824F7708, 824F8248). A teammate has
    // the street voice of its place in the team (824A9DC8) and words of its own for two lines (824A50D4): 414 for the taunt 400, 912 for 910.
    std::pair<int, int> one_of(const std::vector<int>& skaters, int id) {
        std::array<std::vector<int>, 2> voices; // pros, street voices
        for (const int skater : skaters)
            if (const int who = skater > 0 && skater_speech_character ? skater_speech_character(skater) : 0; who >= 89) voices[1].push_back(who);
            else if (who > 0 && who < 30) voices[0].push_back(who);
        const auto draw = [&]() -> std::uint32_t { return random_ ? static_cast<std::uint32_t>((*random_)()) : pro_seed_; };
        const auto& from = voices[voices[0].empty() || (!voices[1].empty() && draw() % 4 == 0) ? 1u : 0u];
        if (from.empty()) return {39, id};
        const int who = from[draw() % from.size()];
        if (who < 100 || who > 103) return {who, id};
        return {(teammate_is_male && !teammate_is_male(who - 99) ? std::array{94, 95, 93, 96} : std::array{90, 91, 92, 89})[static_cast<std::size_t>(who - 100)],
                id == 400 ? 414 : id == 910 ? 912 : id};
    }
    // A line of the speech projects in a cutscene. 39, "one of the skaters there", is somebody of its cast (whom the graph submitted), but never the first.
    void say_in_scene(int character, int id, const std::vector<int>& cast) {
        if (character == 39) {
            std::tie(character, id) = one_of({cast.begin() + (cast.empty() ? 0 : 1), cast.begin() + static_cast<std::ptrdiff_t>((std::min)(cast.size(), std::size_t{5}))}, id);
            if (character == 39) return;
        }
        speech_requests_.push_back({character, id, -1, speech_.host, {}, speech_.type, false, true});
    }
    // 8255C310: at the sign-up of a film or an Own the Spot the camera man calls the player over, once in a session.
    void call_out() {
        static std::set<std::string> called;
        for (const auto* m : host_.nearby_signups())
            if (m->called_out && called.insert(m->id).second) say(40, m->challenge_type == 9 ? 704 : 703);
    }
    // The running challenge as the audio system sees it (82488330).
    reactions::Challenge speech_facts() const {
        auto facts = speech_;
        if (!running_) return facts;
        if (goofy_vs_regular_ && !player_regular) std::swap(facts.team_bits[0], facts.team_bits[1]); // (the stance is known only after a start on arrival)
        if (hud_timer_ && component_visible(kTimerHud)) facts.left = seconds_of(hud_timer_).value_or(0.f);
        facts.solo_run = contest_run_type_ == 1 || contest_run_type_ == 2;
        for (const auto& [id, entry] : board_) {
            const bool mate = teammate_index(id).has_value();
            facts.standings.push_back({id, entry.value, facts.team && id != 0 && !mate ? 1 : 0, mate});
        }
        std::stable_sort(facts.standings.begin(), facts.standings.end(), [](const auto& a, const auto& b) { return a.points > b.points; });
        if (points_frame_) facts.since_points = static_cast<float>(runtime_.frame() - *points_frame_) * kStep;
        if (!facts.team)
            for (const auto& row : results_final_.rows) if (row.set && row.place == 1) facts.leader = row.player;
        if (contest_round_ >= 1 && static_cast<std::size_t>(contest_round_) <= speech_parts_.size()) facts.part = bit(speech_parts_[static_cast<std::size_t>(contest_round_ - 1)]);
        return facts;
    }
    std::pair<int, float> take_fallen() { return std::exchange(fallen_, {}); } // the contestant who has just come off the board (0 none), and how far from the player
    std::vector<MissionSpeech> take_speech_requests() {
        const auto lines = host_.take_presentation_speech();
        if (activity_)
            for (const auto& [who, line] : lines) managers_.speak(*activity_, who, line);
        return std::exchange(speech_requests_, {});
    }
    bool take_hush() { return std::exchange(hushed_, false); } // the run has begun: whoever was still talking about it is cut off
private:
    std::vector<AiTeleport> ai_teleports_;
    std::vector<MissionSpeech> speech_requests_;
    bool hush_ = false, hushed_ = false;                      // a run's start cuts the voices off (the contests and most of the story's first challenges)
    reactions::Challenge speech_;                             // the running challenge for the voices: what does not change while it runs
    int intro_line_ = 0;                                      // what the announcer says over a team contest's introduction
    std::vector<int> speech_parts_;                           // per round, which sentences about the overall standings fit it (1, 2, 3 ...)
    std::optional<std::uint64_t> points_frame_;               // when the contest last counted something the player did
    std::pair<int, float> fallen_{};
    std::set<int> down_;                                      // the contestants who are off their boards
    static std::uint32_t bit(int n) { return n >= 1 && n <= 32 ? 1u << (n - 1) : 0u; }
    std::set<int> reels_played_;                              // the highlight reels whose scenes the game has played
    std::map<int, int> teams_;                                // ==== career story ==== skater id -> team 0 | 1 (Online.SetTeam)
    struct TeamRow { float value = 0.f; int rank = 1; bool highlight = false; };
    std::array<TeamRow, 2> team_rows_;
    std::array<std::string, 2> team_names_;                   // Teams.SetName, without the '#'
    bool marker_set_blocked_ = false, marker_use_blocked_ = false, marker_set_request_ = false, marker_clear_request_ = false; // SessionMarker.*
    struct { bool set{}, use{}, use_in_bail{}, gone_at_the_end{}; } marker_rules_; // the running challenge's
    bool high_camera_{};
    bool marker_spawn_request_ = false, marker_return_request_ = false, marker_on_arrival_ = false, player_moving_ = false;
    std::optional<PlayerMove> player_move_;
    std::optional<missions::Mission::EndPlace> end_place_;
    bool fresh_world_ = false;
    missions::ChallengeFades loading_;                        // only its loading fader: the Managers fade the challenge
    std::map<const void*, std::vector<Marker>> markers_;      // by VisualIndicators group
    std::vector<MusicTrigger> music_triggers_;                // ChallengeMusic.PlayMusic and the game's own
    std::vector<CrowdCue> crowd_cues_;
    bool crowd_ = false;                                      // the running contest has one
    Music music_;
    Sound sound_;
    std::map<std::uint64_t, TriggerIndicator> trigger_indicators_; // AddTriggerIndicator, by volume id
    // A challenge's own marks on the round minimap, by handle: a race's gates and finish, a Domination's spots.
    struct MapMark { float x{}, z{}; std::string icon; std::array<float, 3> colour{1.f, 1.f, 1.f}; bool visible = true; };
    std::map<const void*, MapMark> map_marks_;
    static constexpr std::array<std::array<float, 3>, 6> kColours{{{.502f, 0.f, 0.f}, {0.f, .325f, .651f}, {.875f, .639f, 0.f}, {.188f, .518f, .086f}, {.29f, 0.f, .502f}, {.89f, .439f, 0.f}}}; // 824FF8A8: the skaters'
    bool board_teams_ = false;
    std::vector<std::string> shown_rows_;
    std::map<int, missions::Point> riders_;                    // challenge AI skaters
    std::map<int, missions::Point> last_points_;               // each skater's feet at the last trigger test
    std::vector<std::uint64_t> player_volumes_;
    std::set<std::string> not_acted_, unanswered_, skipped_;

    static challenge::Runtime& with_offline_natives(challenge::Runtime& runtime) {
        challenge::bind_offline_natives(runtime);
        return runtime;
    }
    static int integer(const challenge::Request& r, std::size_t index) {
        if (index >= r.args.size()) return 0;
        if (const auto* n = std::get_if<float>(&r.args[index])) return static_cast<int>(std::lround(*n)); // (Call::integer)
        if (const auto* b = std::get_if<bool>(&r.args[index])) return *b ? 1 : 0;
        return 0;
    }
    // A retail record's element: the big-endian word at `at`, and the text such a word points at in the record's heap.
    static std::uint32_t word(const challenge::Runtime::Element& e, std::size_t at) {
        return std::uint32_t(e.bytes[at]) << 24 | std::uint32_t(e.bytes[at + 1]) << 16 | std::uint32_t(e.bytes[at + 2]) << 8 | e.bytes[at + 3];
    }
    static std::string words(const challenge::Runtime::Element& e, std::size_t at) {
        const std::size_t from = word(e, at);
        if (!from || from >= e.heap.size()) return {};
        const auto* begin = reinterpret_cast<const char*>(e.heap.data()) + from;
        return std::string(begin, std::find(begin, reinterpret_cast<const char*>(e.heap.data()) + e.heap.size(), '\0'));
    }
    // The marker of a VisualIndicators record (tVisualEditorData, 80 bytes: +0 the kind, +16 the line's guid, +24 the locator's name, +40 / +64 the keys).
    std::optional<Marker> marker_of(const challenge::Runtime::Element& element) const {
        const auto* mission = host_.active_mission();
        if (!mission || element.bytes.size() < 72) return std::nullopt;
        const auto key = [&](std::size_t at) { return std::uint64_t{word(element, at)} << 32 | word(element, at + 4); };
        if (word(element, 0) == 1) return Marker{key(16), 0, 0, {}, {}};
        const auto name = words(element, 24);
        const auto* locator = catalog_.locator(*mission, name, true); // (one in another challenge's arena is not there)
        return locator ? std::optional{Marker{0, key(40), key(64), name, locator->matrix}} : std::nullopt;
    }
    // Position slot `slot` of the place a request names (its 2nd argument).
    std::optional<std::array<float, 16>> place(const challenge::Request& r, int slot) const {
        const auto* mission = host_.active_mission();
        const auto name = text(r, 1);
        auto at = mission ? catalog_.place(*mission, name, slot) : std::nullopt;
        if (!at) std::cout << "CHALLENGE_HOST " << id_ << " " << r.name << ": no place named \"" << name << "\"" << std::endl;
        return at;
    }
    void place_ai(const challenge::Request& r, int slot) {
        const int id = integer(r, 0);
        contestants_.erase(id); // (what he was doing is over)
        if (const auto at = place(r, slot)) ai_teleports_.push_back({id, *at});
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
    std::vector<std::size_t> competitor_order_; // the AI slots' order -> entry of the list; empty: the list's own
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
        const bool lengths = out.type == 11;
        const auto points = [&](const ResultsRow& row) { return lengths ? row.number : static_cast<float>(row.score); };
        const auto score = [&](const ResultsRow& row) { return lengths ? "#" + assets::fe_distance(row.number, host_.units()) : results_score(row); };
        std::array<std::vector<const ResultsRow*>, 2> members; // the best first (825BCDC8)
        for (std::size_t t = 0; t < 2; ++t) {
            for (const auto& row : t == 0 ? results_round_.rows : results_round_.second) if (row.set) members[t].push_back(&row);
            std::stable_sort(members[t].begin(), members[t].end(), [&](const ResultsRow* a, const ResultsRow* b) { return points(*a) > points(*b); });
        }
        std::array<std::vector<int>, 2> ranks; // among both teams' members (825BCE90): two of the same score share theirs
        std::size_t a = 0, b = 0;
        for (int rank = 1; a < members[0].size() || b < members[1].size();) {
            const bool red = b == members[1].size() || (a < members[0].size() && points(*members[0][a]) >= points(*members[1][b]));
            const bool blue = a == members[0].size() || (b < members[1].size() && points(*members[1][b]) >= points(*members[0][a]));
            if (red) ranks[0].push_back(rank), ++a;
            if (blue) ranks[1].push_back(rank), ++b;
            rank += red + blue;
        }
        for (std::size_t t = 0; t < 2; ++t) {
            auto& team = out.teams[t];
            const auto& summary = results_final_.rows[t];
            team.name = "#" + (!team_names_[t].empty() ? team_names_[t] : t == 0 ? team_name : std::string());
            team.place = summary.place;
            team.score = out.type == 16 ? results_time(summary) : score(summary);
            team.second = "#" + std::to_string(summary.extra);
            for (std::size_t k = 0; k < members[t].size(); ++k) {
                const auto& row = *members[t][k];
                // 825BD398's four cells; the movie shows as many as the type has columns
                team.rows.push_back({"#" + std::to_string(ranks[t][k]), "#" + skater_name(row.player), score(row),
                                     out.type == 14 ? assets::leaderboard_hud_value(0, static_cast<int>(row.number), 0.f) : results_time(row)});
                if (row.player == 0) { out.local_team = static_cast<int>(t); out.local_row = static_cast<int>(k); }
            }
        }
        return out;
    }
    // 825BCB88, 825BCCB8: below 0 the skater did not finish
    static std::string results_score(const ResultsRow& row) { return row.score < 0 ? std::string("ID_RACE_DNF") : assets::leaderboard_hud_value(0, row.score, 0.f); }
    static std::string results_time(const ResultsRow& row) { return row.time < 0.f ? std::string("ID_RACE_DNF") : "#" + assets::HudHomScoringScreen::time_text(row.time); }
    std::vector<assets::EndChallengeTable> results_tables() const {
        std::vector<assets::EndChallengeTable> tables;
        const auto add = [&](const ResultsBlock& block, int group) {
            assets::EndChallengeTable table;
            table.type = block.menu_type; table.group = group; table.self_rank = block.self_rank; table.title = block.title.empty() ? std::string("#") : block.title;
            table.columns = block.columns;
            for (const int option : block.options) table.options.push_back(static_cast<assets::EndMissionOption>(option));
            for (const auto& row : block.rows)
                if (row.set) {
                    assets::EndChallengeTable::Row out;
                    out.place = row.place; out.name = "#" + skater_name(row.player); out.number = row.number;
                    out.score = results_score(row);
                    out.status = row.status;
                    out.time = results_time(row);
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
    // A 1-Up (the graph `1up`): its result is the throw-down screen (Mission.GetEndMissionThrowDownType 1).
    bool throwdown() const { return activity_ && activity_->graph.name == "1up"; }
    // The DPO HUD's data (HUD2 component 15) for the game's hud2/dpo movie.
    std::optional<assets::DpoHudModel> dpo_model() const {
        if (!component_visible(kDpoHud) || dpo_ == assets::DpoHudModel{}) return std::nullopt;
        auto model = dpo_;
        model.units = host_.units();
        return model;
    }
    std::string local_player_name; // the profile name (TU3 PlayersBackEnd name of the local player); empty: "Player"
    // ==== career story ==== team challenges: the save's team name (Progression.GetTeamName), the teammates' names in roster
    // order (TeamData member records), and the game's string table for Localize.ConvertText (key -> text, UTF-8)
    std::string team_name;
    std::vector<std::string> teammate_names;
    std::function<std::optional<std::string>(const std::string& key)> localize;
    std::optional<assets::LeaderboardHudModel> leaderboard_model() const {
        const int players = (std::max)(board_players_, board_.empty() ? 0 : board_.rbegin()->first + 1);
        if (!component_visible(kLeaderboardHud) || players == 0) return std::nullopt;
        assets::LeaderboardHudModel model;
        model.menu_type = board_type_;
        model.units = host_.units();
        model.show_players = board_show_players_;
        model.variant = board_variant_; // a string id: the game localizes it
        model.teams = board_teams_ && !teams_.empty();
        if (model.teams)
            for (std::size_t t = 0; t < 2; ++t) {
                auto& team = model.team[t];
                team.number = team_rows_[t].value;
                team.value = static_cast<int>(team.number);
                team.rank = team_rows_[t].rank;
                team.highlight = team_rows_[t].highlight;
                team.name = !team_names_[t].empty() ? team_names_[t] : t == 0 ? team_name : std::string();
            }
        for (int id = 0; id < players && id < 8; ++id) { // MAX_PLAYERS_AVAILABLE = 8
            assets::LeaderboardHudModel::Row row;
            const auto it = board_.find(id);
            row.rank = it != board_.end() && it->second.rank > 0 ? it->second.rank : id + 1; // TU3 default rank: slot + 1
            row.number = it != board_.end() ? it->second.value : 0.f;
            row.value = static_cast<int>(row.number);
            row.timed = it != board_.end() && it->second.timed;
            row.turn = it != board_.end() && it->second.turn;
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
    // The score boxes in words, for the trace: the DPO HUD's title and numbers, then the leaderboard HUD by rank.
    std::vector<std::string> graph_rows() const {
        std::vector<std::string> rows;
        const auto number = [](float value) {
            const float rounded = std::round(value);
            if (std::abs(value - rounded) < 0.005f) return std::to_string(static_cast<long long>(rounded));
            char text[32];
            std::snprintf(text, sizeof text, "%.2f", value);
            return std::string(text);
        };
        if (const auto boxes = dpo_model())
            for (std::size_t i = 0; i < (boxes->two ? 2u : 1u); ++i) {
                const auto& box = boxes->boxes[i];
                const auto part = [&](float value) { return number(box.format == 2 ? std::floor(value) : value); }; // (a time: whole seconds)
                const auto value = box.first < 0.f ? std::string() : part(box.first) + " / " + part(box.second);
                if (box.title.size() > 1 && box.title.front() == '#') rows.push_back(box.title.substr(1) + (value.empty() ? std::string() : ": " + value));
                else { // a HAL id: the label localizes it when it is the whole text
                    if (box.title != "#") rows.push_back(box.title);
                    if (!value.empty()) rows.push_back(value);
                }
            }
        if (const auto board = leaderboard_model()) {
            if (board->teams)
                for (const auto& team : board->team) rows.push_back(std::to_string(team.rank) + " " + team.name + (team.highlight ? " *" : "") + ": " + number(team.number));
            auto order = board->rows;
            std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.rank < b.rank; });
            const bool letters = activity_ && activity_->graph.name == "1up"; // the value is the number of letters
            if (board->show_players)
                for (const auto& row : order) {
                    const auto lit = static_cast<std::size_t>(std::clamp(row.number, 0.f, 3.f));
                    rows.push_back(row.name + ": " + (letters ? std::string("1UP").substr(0, lit) + std::string(3 - lit, '-')
                                                      : board->menu_type == 4 ? assets::leaderboard_hud_value(4, row) : number(row.number)));
                }
        }
        return rows;
    }
    // An argument as the text a message shows: a string as it is, a number without a fraction when it has none.
    static std::vector<std::string> message_args(const challenge::Request& r, std::size_t first) { // a central message's s1..s4
        std::vector<std::string> args;
        for (std::size_t i = first; i < first + 4 && i < r.args.size(); ++i) args.push_back(shown(r, i));
        while (!args.empty() && args.back().empty()) args.pop_back();
        return args;
    }
    static std::vector<std::string> comma_list(const std::string& list) {
        std::vector<std::string> args;
        std::string item;
        for (const char c : list) { if (c == ',') { args.push_back(item); item.clear(); } else item.push_back(c); }
        if (!list.empty()) args.push_back(item);
        return args;
    }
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
    void set_dpo(const challenge::Request& r) { // HUD2.DPO*(HUD group, value ..., box = -1: both)
        const auto what = std::string_view(r.name).substr(8);
        if (what == "UseSecondDPO") { dpo_.two = boolean(r, 1); return; }
        const std::size_t at = what == "SetParams" ? 3 : 2;
        const int only = r.args.size() > at ? integer(r, at) : -1, value = r.args.size() > 1 ? integer(r, 1) : -1;
        for (int i = 0; i < 2; ++i) {
            if (only >= 0 && only != i) continue;
            auto& box = dpo_.boxes[static_cast<std::size_t>(i)];
            if (what == "SetTitle") box.title = text(r, 1);
            else if (what == "SetFormatType") box.format = integer(r, 1);
            else if (what == "SetParams") { box.first = real(r, 1); box.second = real(r, 2); }
            else if (what == "SetTeamColour") { box.team = value == 0 || value == 1 ? value : 2; box.highlight = box.team == 2 ? 1 : 4 + box.team; } // 828531F0
            else if (what == "SetHighlight") box.highlight = box.team == 2 ? (value < 0 ? 1 : value) : (value == 2 ? 6 : 4) + box.team;             // 8266AE68
            else if (what == "SetStatus" && i == 0) dpo_.status = integer(r, 1);
        }
    }
    void reset_board() { // 8266A5D0
        board_.clear();
        team_rows_ = {};
        board_variant_.clear();
        board_type_ = 14;
        board_players_ = 0;
        board_teams_ = false;
        board_show_players_ = true;
    }
    // ==== career story ==== what the race manager writes into the standings and the score boxes itself (RECOVERED, TU3 82560468)
    void show_race() {
        if (!managers_.race_active()) return;
        const auto& racers = managers_.racers();
        const auto killed = managers_.race_killed_time();
        const auto me = racers.find(0);
        const int count = static_cast<int>(racers.size());
        if (board_teams_) { // a place is worth the more, the fewer are before it
            std::array<int, 2> score{};
            int first = 0;
            for (const auto& [id, racer] : racers) {
                if (racer.team != 0 && racer.team != 1) continue;
                if (racer.rank == 1) first = racer.team;
                if (racer.rank < count && (racer.finished || !racer.disconnected)) score[static_cast<std::size_t>(racer.team)] += count + (count <= 4 ? 1 : 0) - racer.rank;
            }
            if (score[0] != score[1]) first = score[1] > score[0] ? 1 : 0;
            for (int team = 0; team < 2; ++team) team_rows_[static_cast<std::size_t>(team)].rank = team == first ? 1 : 2;
            if (me != racers.end()) {
                auto& box = dpo_.boxes[killed ? 1 : 0];
                box.first = static_cast<float>(me->second.rank);
                box.second = static_cast<float>(count);
            }
        } else {
            if (race_ticks_ >= 30) {
                race_ticks_ = 0;
                for (const auto& [id, racer] : racers) board_[id] = {racer.finished ? racer.finish_time : racer.gap, racer.rank, racer.finished, false};
            }
            ++race_ticks_;
        }
        if (killed && me != racers.end()) {
            const float time = managers_.race_time(me->second), left = *killed - time;
            dpo_.boxes[0].first = time;
            dpo_.boxes[0].second = (std::max)(0.f, left);
            dpo_.status = left < 0.f ? 4 : me->second.finished ? 3 : left < 10.f ? 1 : 0;
        }
    }
    static float real(const challenge::Request& r, std::size_t index, float fallback = 0.f) {
        if (index >= r.args.size()) return fallback;
        if (const auto* n = std::get_if<float>(&r.args[index])) return *n;
        return fallback;
    }
    // ==== contests ==== the AI contestants' scores in the rounds where everybody skates at once. TU3: the AI skaters ride their
    // paths and their tricks score through the trick system, i.e. the graph only ever sees each skater's own cMsgSequenceBegin /
    // cMsgSequenceComplete / cMsgAirCompleted / cMsgGrindCompleted and spot-volume trigger messages (contract: session notes
    // graphs\contest-ai-scoring-contract.md). A contestant on a recorded line does that (judge_rider). One without (street_dwtn_04,
    // vert_dwtn_03 round 3, vert_ind_01, the *_dwgh_01, no scorer data) has a MODEL (INFERRED, a stand-in) that posts exactly those
    // messages. Scale: the only retail numbers for an AI's round score are the solo rounds'
    // SoloRunAIScoreMin / Max (the script assigns them itself); per second of round time they give a rate per contest family,
    // and a model contestant's round total is rate x RoundTime (best-single rounds: its best sequence). The metric rounds
    // (air height / distance, grind length, metres) have no number in the data: plain plausible ranges.
    // The trigger volumes a field names (tTriggerVolumeInstanceID: a text, then the id).
    std::vector<std::uint64_t> trigger_ids(const assets::ChallengeDb::Ref& record, std::string_view field) const {
        std::vector<std::uint64_t> out;
        if (const auto* list = db_.field(record, field); list && list->array)
            for (const auto& item : list->array->items)
                if (item.size() >= 16) {
                    std::uint64_t id = 0;
                    for (std::size_t i = 8; i < 16; ++i) id = id << 8 | item[i];
                    if (id) out.push_back(id);
                }
        return out;
    }
    struct ContestRound { int variant{}, run_type{}; float time{90.f}, adjust{1.f}, target{}; bool cumulative{}; std::vector<std::uint64_t> spots;
        std::vector<std::array<std::uint64_t, 5>> indicators; }; // (size, kind, GUID, class, key) of each VisualIndicators element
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
        if (const auto* v = db_.field(record, std::uint64_t{0xC8ADFE5CD4E0E26Bull}); v && !v->array && v->raw.size() >= 4) out.target = static_cast<float>(v->as_int32()); // the points a demo wants
        out.spots = trigger_ids(record, "SpotVolumes");
        // the round's VisualIndicators (setup_round: VisualIndicators.AddIndicator(group, CurRound.VisualIndicators[i])): the
        // 80-byte tVisualIndicator records as the objectives' (kind, spline GUID at +16, indicator class / key at +32 / +40)
        if (const auto* shown = db_.field(record, assets::attrib_hash64("VisualIndicators")); shown && shown->array)
            for (const auto& item : shown->array->items) {
                const auto word = [&](std::size_t at) { std::uint64_t v = 0; for (std::size_t i = 0; i < 8 && at + i < item.size(); ++i) v = v << 8 | item[at + i]; return v; };
                out.indicators.push_back({item.size(), item.size() >= 4 ? word(0) >> 32 : 0, word(16), word(32), word(40)});
            }
        return out;
    }
    // How often it lands a trick (RECOVERED: 8245FFD8 from the character's `ai_skater_profiles` record, 82460460): its `ai_characters`
    // record (ai_character: the order is shuffled) names the profile. The player's own team mates are `teammate_01` .. (83043F24, 8256D838).
    contest_ai::Profile contest_profile(int id) const {
        contest_ai::Profile out;
        const auto mate = teammate_index(id);
        const auto record = ai_character(id).value_or(mate ? "teammate_0" + std::to_string(*mate + 1) : std::string{});
        if (!character_exists(record)) return out;
        const auto* spec = db_.field(ai_records_.at(record), std::uint64_t{0x1540C7101EAEF5A6ull});
        const auto profile = spec ? db_.find("data/db/skatercollections", spec->refspec().class_key, spec->refspec().key) : assets::ChallengeDb::Ref{};
        if (!profile) return out;
        const auto number = [&](std::uint64_t key, float fallback) { const auto* v = db_.field(profile, key); return v ? v->as_float() : fallback; };
        out.land_percent = {number(0x913D2B5F07880189ull, 100.f), number(0xF83A843573435E6Cull, 90.f), number(0x06025FDC568AA983ull, 75.f)}; // layout +392, +384, +388
        out.land_spin_factor = number(0x1DD7BEA0203DD57Bull, 1.f);
        if (const auto* v = db_.field(profile, std::uint64_t{0x6DBAF7AD6CDE6A16ull}); v && !v->raw.empty()) out.grabs = v->raw.front() != 0; // layout +400 (the AI's settings +51)
        return out;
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
    // The contestants score while the graph is in run_round (the bridge sees a state once per tick).
    void watch_contest_round() {
        if (!activity_ || activity_->graph.name != "contest_shared") return;
        const auto state = activity_->graph.state_name();
        if (state == contest_state_) return;
        contest_state_ = state;
        contest_ai_.clear();
        contestants_.clear();
        if (state == "run_round") start_contest_ai();
    }
    void start_contest_ai() {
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
                      << (round->cumulative ? " cumulative" : " best single") << ", " << round->time << " s, AI adjustment " << round->adjust << " (score model, for those who have no line to ride)" << std::endl;
        for (const auto& i : round->indicators)
            std::cout << "CHALLENGE_BRIDGE contest round " << contest_round_ << " indicator: " << i[0] << " bytes, kind " << i[1] << ", guid 0x" << std::hex << i[2] << " class 0x" << i[3] << " key 0x"
                      << i[4] << std::dec << std::endl;
        // the round's spot volumes (a sequence scores only after the skater entered one): how many the volume watch can test
        if (const auto* mission = host_.active_mission(); mission && !contest_spots_.empty()) {
            std::size_t known = 0, testable = 0, inside = 0;
            const auto at = host_.last_point();
            const auto& body = host_.last_body();
            for (const auto spot : contest_spots_)
                for (const auto& volume : mission->volumes)
                    if (volume.id == spot) {
                        ++known;
                        if (!volume.supported) continue;
                        ++testable;
                        if (volume.overlaps(body)) ++inside;
                        std::cout << "CHALLENGE_BRIDGE spot volume 0x" << std::hex << spot << std::dec << ' ' << volume.name << " centre " << volume.center[0] << ',' << volume.center[1] << ','
                                  << volume.center[2] << " half " << volume.half[0] << ',' << volume.half[1] << ',' << volume.half[2] << " | player " << at[0] << ',' << at[1] << ',' << at[2] << std::endl;
                    }
            std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] contest round " << contest_round_ << ": " << contest_spots_.size() << " spot volume(s), " << known
                      << " in the catalogue, " << testable << " testable, the player inside " << inside << std::endl;
        }
    }
    // ==== contests ==== ContestLoad (8248AD20): the crowd of a contest whose global data has one (not the demos, vert_dwtn_03 ...)
    void load_crowd() {
        if (!activity_) return;
        const auto& global = activity_->records.global_data;
        const auto& local = activity_->records.local_data;
        const auto* has = global ? db_.field(global, std::uint64_t{0xB2B79D0B0E1D8866ull}) : nullptr;
        if (!has || has->raw.empty() || !has->raw.front() || !local) return;
        CrowdCue cue{.kind = CrowdCue::Kind::load};
        if (const auto* v = db_.field(local, std::uint64_t{0xBCC42BA112868865ull})) cue.tuning = v->refspec().key; // CrowdTuning
        if (const auto* v = db_.field(local, std::uint64_t{0xFAF18C29FE10A934ull}); v && v->array)
            for (const auto& bank : v->array->items) if (bank.size() >= 4) cue.banks.push_back(bank[3]);
        if (const auto* v = db_.field(local, std::uint64_t{0x16BD53ABB0F7D19Dull})) cue.scene_state = v->as_u32(); // NISSpeaker
        if (const auto* v = db_.field(local, std::uint64_t{0x232D684A392208D4ull})) cue.round_state = v->as_u32(); // ContestSpeaker
        if (!cue.tuning) return;
        crowd_ = true;
        crowd_cues_.push_back(std::move(cue));
    }
    void unload_crowd() { if (std::exchange(crowd_, false)) crowd_cues_.push_back({.kind = CrowdCue::Kind::unload}); }
    // ==== contests ==== the messages of what contestant `skater` has done (82DF0878: grind, air, sequence, as the scorer has them)
    void contest_event(int skater, const contest_ai::Event& e) {
        using Kind = contest_ai::Event::Kind;
        const float frame = static_cast<float>(runtime_.frame()), id = static_cast<float>(skater);
        const auto bias = ai_bias_.find(skater); // (82DAC678: on everything it scores)
        const float score = bias == ai_bias_.end() ? e.score : std::floor(e.score * bias->second);
        if (e.kind == Kind::points) {
            if (crowd_) crowd_cues_.push_back({.kind = CrowdCue::Kind::points, .points = static_cast<int>(score)});
            return;
        }
        if (trace_ && e.kind == Kind::sequence_end)
            std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] contest skater " << skater << (e.wiped ? " bails: " : " lands a sequence: ") << score << " (" << e.tricks << " tricks)" << std::endl;
        if (e.kind == Kind::sequence_begin) runtime_.post(challenge::Message{challenge::hash32("cMsgSequenceBegin"), {{"PlayerID", id}}});
        else if (e.kind == Kind::sequence_end) {
            ai_types_[skater] = e.types;
            runtime_.post(challenge::Message{challenge::hash32("cMsgSequenceComplete"),
                                             {{"PlayerID", id}, {"SequenceScore", score}, {"StartVisualGameTick", frame}, {"StartTick", frame}, {"TotalTrickCount", static_cast<float>(e.tricks)},
                                              {"StoredTrickCount", static_cast<float>((std::min)(e.tricks, 4))}, {"Wipedout", e.wiped}, {"UsedSessionMarker", false}, {"StartSimGameTick", frame}}});
            if (pro_run_ && pro_run_->id == skater && !e.wiped) pro_lands(skater, score);
        } else if (e.kind == Kind::air) {
            ai_metric_[skater] = {e.height, e.distance};
            runtime_.post(challenge::Message{challenge::hash32("cMsgAirCompleted"), {{"PlayerID", id}, {"Wipedout", e.wiped ? 1.f : 0.f}, {"UsedSessionMarker", false}, {"FirstScorableId", 0.f}, {"WasSketchy", false}}});
        } else
            runtime_.post(challenge::Message{challenge::hash32("cMsgGrindCompleted"),
                                             {{"PlayerID", id}, {"Wipedout", 0.f}, {"UsedSessionMarker", false}, {"GrindLength", e.distance}, {"PathedSplineID", challenge::U64{0}}, {"LocalSplineID", challenge::U64{0}}}});
    }
    void tick_contest_ai() {
        for (auto& [skater, ai] : contest_ai_) {
            if (ai.next >= ai.events.size() || runtime_.frame() < ai.events[ai.next].frame) continue;
            const auto event = ai.events[ai.next++];
            const float id = static_cast<float>(skater);
            if (trace_) std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] contest skater " << skater << (event.kind == 0 ? " lands a sequence: " : event.kind == 1 ? " lands an air: " : " ends a grind: ") << event.value << std::endl;
            if (event.kind == 0) {
                if (crowd_) crowd_cues_.push_back({.kind = CrowdCue::Kind::points, .points = static_cast<int>(event.value)});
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
    }
    // ==== 1-Up ==== the pro's run. It rides the challenge's recorded lines (AI.StartPath) and scores what it lands there, times the score bias
    // (judge_rider). Where nobody rides (headless without --ride, no scorer data) the run is a SCORE MODEL (HOST): three landed
    // sequences across the run's TimeLimit whose total follows the challenge's own AIPathScoreThreshold* fields (the player's run
    // score above which the graph raises the pro to that level) and the bias the graph set.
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
                  << " (score model, for a run nobody rides)" << std::endl;
    }
    void tick_pro_run() {
        if (!pro_run_ || pro_run_->next >= pro_run_->landings.size() || runtime_.frame() < pro_run_->landings[pro_run_->next].first) return;
        const float score = pro_run_->landings[pro_run_->next++].second;
        if (trace_) std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] 1-Up opponent " << pro_run_->id << " lands a sequence: " << score << std::endl;
        pro_lands(pro_run_->id, score);
    }
    // A landed sequence completes the pro's one goal (1up_sequence_anywhere) while its run counts; the graph then asks for its score
    // (Trick.GetCompletedSequenceScore), as it does for the player.
    void pro_lands(int id, float score) {
        ai_sequence_score_[id] = score;
        for (const auto& group : managers_.groups())
            if (group->activity == activity_ && group->player == id && group->evaluate && !group->objectives.empty()) {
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

    bool nis_waiting(int who) const {
        return std::any_of(nis_queue_.begin(), nis_queue_.end(), [&](const Nis& nis) { return nis.who == who; });
    }
    // The scenes in line go; the one on show stays in line until the game has stopped it.
    void stop_scenes() {
        nis_kill_ = true;
        nis_queue_.erase(nis_queue_.begin() + (nis_playing_ ? 1 : 0), nis_queue_.end());
    }
    int last_frame() const { return last_recorded_frame ? last_recorded_frame() : static_cast<int>(runtime_.frame()); }
    // Whatever the presentation events hold lets go: TU3 aborts each event of a group it removes (82DBA8F8).
    void release() {
        if (hold_.pinned) pinned_.erase(0);
        hold_ = {};
        if (nis_playing_ && nis_queue_.front().who > 0) nis_kill_ = true; // (it stays in line until the game has stopped it)
        nis_queue_.erase(std::remove_if(nis_queue_.begin() + (nis_playing_ ? 1 : 0), nis_queue_.end(), [](const Nis& nis) { return nis.who > 0; }), nis_queue_.end());
    }
    // The presentation events that are not the mission host's: what to wait for, nothing when it is not one of these either.
    std::optional<PresentationDirector::Wait> present(const missions::PresentationEvent& event) {
        const PresentationDirector::Wait at_once;
        const float number = static_cast<float>(std::atof(event.arg1.c_str()));
        const bool yes = MissionHost::iequals(event.arg1, "true");
        switch (event.type) {
        case 0: case 1: { // FadeIn, FadeOut
            const auto effect = event.type == 0 ? challenge::Managers::FadeIn : challenge::Managers::FadeOut;
            managers_.start_effect(effect, number);
            return [this, effect](float) { return managers_.effect_over(effect); };
        }
        case 5: case 19: { // NIS; Replay (8257ACA0): the last arg1 seconds of the recording, by a scene
            Nis nis{++nis_ticket_, event.type == 5 ? event.arg1 : event.arg2};
            if (nis.scene.empty() || !presents_nis) return at_once;
            if (event.type == 19) nis.frames = {(std::max)(0, last_frame() - 60 * static_cast<int>(number)), last_frame()};
            nis_queue_.push_back(std::move(nis));
            return [this, ticket = nis_ticket_](float) { return !nis_waiting(ticket); };
        }
        case 6: hold_.pinned = pinned_.insert(0).second || hold_.pinned; return at_once; // PinLocalPlayer
        case 7: unpin_player(); return at_once;                                          // UnpinLocalPlayer
        case 8: // TeleportLocalPlayer (82D54C90 with half a second): the world in arg2 is always this one
            if (event.arg1.empty()) return at_once;
            managers_.teleport(challenge::Request{"AI.RepositionAI", {0.f, event.arg1, 0.f, false, 0.5f, false, false}, {}, activity_}, 0.5f);
            return [this](float) { return !managers_.transition_running(); };
        case 11: case 12: marker_set_blocked_ = event.type == 12; return at_once; // Enable / DisableSetSessionMarker
        case 13: case 14: marker_use_blocked_ = event.type == 14; return at_once; // Enable / DisableUseSessionMarker
        case 23: centrals_.push_back({event.arg1, 0, 0, false, {}}); return at_once; // ShowCentralMessage
        case 28: case 29: return at_once; // GrantAchievement, PreloadNIS: nothing to do here
        case 32: // ClearDMOsWithinVolume
            if (clear_props) clear_props(std::strtoull(event.arg1.c_str(), nullptr, 10));
            return at_once;
        case 35: case 36: hold_.fixed_in_air = event.type == 35; return at_once; // Fix / UnfixSkaterInAir
        case 37: case 38: case 41: case 42: meters_.push_back(event.type); return at_once; // Show / Hide TrickAnalyzer, ManualMeter
        case 43: case 44: hold_.evaluate = event.type == 43; return at_once;     // Enable / DisableEvaluationWhilePaused
        case 45: case 46: hold_.paused = event.type == 45; return at_once;       // Pause / UnpauseSim
        case 47: case 48: hold_.rate = event.type == 47 ? number : 0.f; return at_once; // Set / RestoreSimRate
        case 49: case 50: hold_.minimal_score = event.type == 49; return at_once; // Activate / DeactivateMinimalScoringHUD
        case 51: hold_.input_mask |= static_cast<std::uint32_t>(std::strtoul(event.arg1.c_str(), nullptr, 10)); return at_once; // EnableInputRestrictions
        case 52: hold_.input_mask = 0; return at_once;                                                                           // ClearInputRestrictions
        case 58: case 59: { // WorldScriptCommand, WorldScriptCommandAndWait (828A9E98)
            const std::uint64_t script = std::strtoull(event.arg1.c_str(), nullptr, 10);
            world_scripts_.command(script, event.arg2);
            if (event.type == 58) return at_once;
            return [this, script](float) { return !world_scripts_.running(script); };
        }
        case 65: { // SFX; four of them make no sound, they tell the mixer how a lesson holds the time (82495B78)
            static constexpr std::array<std::string_view, 4> kTimes{"tutorial_off", "tutorial_slowmo", "tutorial_freeze", "tutorial_pause"};
            if (const auto time = std::find(kTimes.begin(), kTimes.end(), event.arg1); time != kTimes.end()) sound_.lesson_time = static_cast<int>(time - kTimes.begin());
            else ui_sounds_.push_back(event.arg1);
            return at_once;
        }
        case 70: hold_.grind_length = yes; return at_once;         // ForceGrindLengthDisplay
        case 71: hold_.bail_time = yes; return at_once;            // ForceBailTimeDisplay
        default: return std::nullopt;
        }
    }

    void open_results(bool won, bool killed) { // the result screen, with the slots and tables the graph has stored
        EndDialog dialog;
        dialog.won = won;
        dialog.killed = killed;
        dialog.options = active_results().options;
        dialog.title = active_results().title;
        dialog.lit = lit_;
        // A contest's round results (first slot Next 13) are not the challenge's result: no win / loss presentation yet.
        // ==== career story ==== a team contest's round dialog has Continue (0) first: it is the round's while the
        // script has not set Results_SetIsFinalResults(true).
        const bool team_round = !teams_.empty() && results_round_active_ && !results_is_final_;
        const bool intermediate = team_round || dialog.options.front() == 13;
        if (!intermediate && dialog.won && !won_presented_) { // a family without the Owned It / Killed It HUD
            won_presented_ = true;
            killed_presented_ = dialog.killed;
            host_.graph_won(dialog.killed);
        }
        if (!intermediate && !dialog.won && !lost_reported_) {
            lost_reported_ = true;
            host_.graph_failed(last_modified_);
        }
        end_dialog_ = std::move(dialog);
    }
    void redo_props() { // RestartChallenge 8255E9E0, 82D55548
        const auto* mission = catalog_.find(id_);
        if (mission && mission->redo_props_on_restart) prop_operations_ = true;
        if (!mission || !mission->fresh_world_on_restart) return;
        fresh_world_ = true;
        world_scripts_.begin(catalog_, *mission); // (what its scripts have put there goes with the world)
    }
    void new_attempt() {
        release();
        centrals_.clear();
        end_dialog_.reset();
        last_modified_.clear();
        won_presented_ = lost_reported_ = killed_presented_ = photo_plain_ = false;
        photo_dip_ = 0;
        lit_ = false;
        sim_paused_ = false;
        inside_.clear();
        camera_skater_ = 0;
        reset_volumes_.clear();
        last_points_.clear();
        stop_scenes();
        pro_run_.reset();
        contest_ai_.clear();
        contestants_.clear();
        contest_round_ = contest_run_type_ = 0;
        contest_state_.clear();
        points_frame_.reset();
        down_.clear();
        fallen_ = {};
    }

public:
    // An accept the bridge did not cause: a new challenge starts its graph; the same challenge again (the host's own restart)
    // restarts it.
    void watch_accepts() {
        if (running_ && !host_.active_mission()) return abandon("the mission host left the challenge");
        if (host_.accepts() == seen_accepts_) return;
        seen_accepts_ = host_.accepts();
        const bool black = std::exchange(dark, false);
        const auto* mission = host_.active_mission();
        if (!mission) return;
        if (running_ && activity_ && id_ == mission->id) {
            runtime_.restart_main();
            new_attempt();
            redo_props();
            if (music_.restarts || music_.kind == 1 || music_.kind == 2) music_triggers_.push_back({kMusicRestarted}); // (a contest's and a race's always do)
            if (crowd_) crowd_cues_.push_back({.kind = CrowdCue::Kind::restart});
            std::cout << "CHALLENGE_HOST " << id_ << ": restarted by the host (restartchallenge)" << std::endl;
            return;
        }
        if (running_) abandon("another challenge was accepted");
        start(mission->id, black);
    }

private:
    void start(const std::string& id, bool black) {
        marker_set_blocked_ = marker_use_blocked_ = marker_set_request_ = false; // (the overrides are the activity's)
        markers_.clear();
        trigger_indicators_.clear();
        map_marks_.clear();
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
        const auto flag = [&](std::uint64_t key, bool otherwise, bool local = false) {
            const auto& record = local ? activity_->records.local_data : activity_->records.global_data;
            const auto* v = record ? db_.field(record, key) : nullptr;
            return v && !v->array && !v->raw.empty() ? v->raw.front() != 0 : otherwise;
        };
        challenge_manuals_connect_ = flag(0x0661A17AA0E5C774ull, true);
        manuals_connect_.clear();
        const auto* record = catalog_.find(id);
        const bool contest = record && (record->challenge_type == 8 || record->challenge_type == 15); // (a contest's graph does it itself)
        connect_volumes_ = challenge_manuals_connect_ || contest ? std::vector<std::uint64_t>{} : trigger_ids(activity_->records.local_data, "ManualWalkConnectInSpotVolumes");
        multiplier_active_ = !contest && !(record && record->challenge_type == 2) && flag(0xCB837EEF50958FBBull, false, true); // (a demo is a contest here)
        marker_rules_ = {flag(assets::attrib_hash64("AllowSessionMarkersToBeSet"), false, true), flag(0x91506D129D7148B7ull, false, true),
                         flag(0xDD99F44939E70AF9ull, false, true), flag(0x533BAABDFE3B8A70ull, false, true)};
        const auto* camera = activity_->records.global_data ? db_.field(activity_->records.global_data, std::uint64_t{0x4AF3B2B0313D4F2Bull}) : nullptr;
        high_camera_ = camera && !camera->array && camera->raw.size() >= 4 && camera->as_int32() == 0; // (1 would be the low one: no record has it; 2 the player's own)
        // What the voices ask about it (82488330): its host and sponsor, and in a team contest what the announcers call the two teams: the player's is 1
        // against a sponsor's; Goofy (9) and Regular (10) go by the player's stance.
        const auto number = [&](std::uint64_t key, int otherwise) {
            const auto* v = activity_->records.local_data ? db_.field(activity_->records.local_data, key) : nullptr;
            return v && !v->array && v->raw.size() >= 4 ? v->as_int32() : otherwise;
        };
        const int rival = number(0xBD6238F76B018F7Aull, 0);
        const bool sides = rival == 9 || rival == 10;
        speech_ = {};
        speech_.id = id;
        speech_.type = record ? record->challenge_type : 55;
        speech_.host = number(assets::attrib_hash64("HostCharacter"), 104);
        speech_.sponsor = bit(number(0x3C660B69FEC6AE3Dull, 0));
        speech_.team = flag(0x68341E15DD55A179ull, false);
        speech_.team_bits = {bit(sides ? 10 : 1), bit(sides ? 9 : rival)}; // (a Regular's: speech_facts)
        intro_line_ = number(0xE217420CB92B15D8ull, 0);
        hush_ = flag(0xD35023F4C43A6421ull, false, true);
        sound_ = {speech_.type, flag(0xF819DAE74AA347B5ull, false, true), flag(0xF80366582AB8737Full, false, true), 0, flag(0x4C89D137B3D2944Eull, false, true)};
        music_ = {number(0x44754347A934FDCDull, 0), speech_.type == 37 || speech_.type == 38, flag(0xBEAFE2539CC67A68ull, false, true)};
        if (const auto first = contest_round(1); first && first->cumulative && speech_.type == 2) speech_.target = first->target;
        speech_parts_.clear();
        if (const auto* parts = activity_->records.local_data ? db_.field(activity_->records.local_data, std::uint64_t{0xFC19949149740049ull}) : nullptr; parts && parts->array)
            for (const auto& item : parts->array->items)
                if (item.size() >= 4) speech_parts_.push_back(item[0] << 24 | item[1] << 16 | item[2] << 8 | item[3]);
        finished_.reset();
        accumulator_ = 0.f;
        pinned_.clear();
        spawned_.clear();
        started_.clear();
        ai_level_.clear();
        ai_bias_.clear();
        ai_filter_ = {ai_filter_.serial + 1};
        contest_respawn_at_start_ = false;
        teams_.clear(); team_names_ = {}; reset_results();
        reset_board();
        dpo_ = {};
        // ==== mission characters ==== (ai_character)
        goofy_vs_regular_ = challenge::goofy_vs_regular(db_, activity_->records.global_data);
        competitor_order_.clear();
        if (!goofy_vs_regular_ && !flag(0x68341E15DD55A179ull, false) && flag(0xDE4FA13F38FB5D7Dull, true)) {
            competitor_order_.resize(challenge::competitor_names(db_, activity_->records.global_data, assets::attrib_hash64("Competitors")).size());
            std::iota(competitor_order_.begin(), competitor_order_.end(), std::size_t{0});
            std::shuffle(competitor_order_.begin(), competitor_order_.end(), std::mt19937(random_ ? static_cast<std::uint32_t>((*random_)()) : pro_seed_));
        }
        components_.clear();
        killed_it_picture_ = false;
        film_tricks_.clear();
        trick_context_ = true;
        hud_timer_.reset();
        hud_countdown_.reset();
        pause_menu_ = true;
        was_wiping_ = false;
        new_attempt();
        ai_teleports_.clear();
        player_move_.reset();
        player_moving_ = marker_on_arrival_ = marker_spawn_request_ = marker_return_request_ = false;
        // TU3 (cTriggerVolumeMessageGroup::Update 0x82DD70E8) tests the player against EVERY trigger volume of the "Challenge"
        // group of the loaded arenas, whatever challenge runs; the graphs compare VolumeID with their own fields
        // (ChallengeBoundary, PhotoChallengeBoundary, OTSTriggerBoundary, FTLEndVolume ...). Here: the volumes the catalogue
        // holds for this challenge (the ones its records reference).
        player_volumes_.clear();
        prop_operations_ = false; // (the accept runs them)
        hom_visuals_ = false;
        if (const auto* mission = host_.active_mission()) {
            hom_visuals_ = mission->challenge_type == 31 || mission->challenge_type == 33; // Hall of Meat and its battles (82568EE0)
            for (const auto& volume : mission->volumes)
                if (volume.supported && volume.id) player_volumes_.push_back(volume.id);
            world_scripts_.begin(catalog_, *mission);
        }
        host_.set_retail_graph(true);
        adopt();
        // The sign-up takes the player to the start in the dark, on the board (cChallengeTeleportManager::OnChallengeSelect 82D55BF0, 1 s; HOST:
        // there it is the D-pad up that does it, before the poster shows). A move of the graph's joins it.
        if (const auto* mission = host_.active_mission(); mission && host_.active_spawn_transform() && mission->takes_to_start())
            managers_.teleport(challenge::Request{kSelected, {0.f}, {}, activity_}, 1.f);
        if (black) loading_.open_loading_screen_now();
        else loading_.loading_screen(true, false); // 82561C88, at every accept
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

    void stop() {
        trick_types_.fill(true); // ==== contests ==== the activity's end: every type scores again (82D5B5C8)
        if (std::exchange(marker_rules_, {}).gone_at_the_end) marker_clear_request_ = true; // CompleteChallenge 82D573D8
        running_ = false;
        unload_crowd();
        speech_ = {};
        sound_ = {};
        intro_line_ = 0;
        if (std::exchange(goofy_vs_regular_, false)) side_mates = draw_side_mates();
        release();
        stop_scenes();
        world_scripts_.end();
        adopted_ = nullptr;
        finished_.reset();
        host_.set_graph_timer(std::nullopt);
        host_.set_retail_graph(false);
        pinned_.clear();
        components_.clear();
        crowds_.clear();
        ++crowd_changes_;
        sim_paused_ = false;
        pause_menu_ = true;
        player_moving_ = fresh_world_ = false;
        loading_ = {};
        managers_.reset_screen();
    }

    void tick() {
        if (!activity_) return stop();
        if (host_.objective_runtime() != adopted_) adopt();
        host_.update_presentation(kStep);
        loading_.update({});
        if (photo_dip_ > 0 && --photo_dip_ == 0) {
            loading_.loading_screen(false, false);
            nis_kill_ = true;
            if (photo_answer_) end_choice(*photo_answer_);
            else {
                photo_plain_ = true;
                open_results(won_presented_, killed_presented_);
            }
        }
        if (hold_.paused && hold_.evaluate) host_.evaluate_held(pad_);
        // ---- the game's messages ----
        // The player's scoring events (the simulation's messages; fields as the exporters name them). cMsgSequenceComplete's
        // Wipedout and every UsedSessionMarker are booleans (the scripts test them for truth); cMsgAirCompleted's and
        // cMsgGrindCompleted's Wipedout is a NUMBER (contest_shared tests `== 0`, skate `== 1`).
        const auto feed = host_.take_graph_feed();
        const float sim_frame = static_cast<float>(runtime_.frame());
        if (feed.sequence_begin) runtime_.post(challenge::Message{challenge::hash32("cMsgSequenceBegin"), {{"PlayerID", 0.f}}});
        if (feed.air_completed)
            runtime_.post(challenge::Message{challenge::hash32("cMsgAirCompleted"), {{"PlayerID", 0.f}, {"Wipedout", feed.air_wiped ? 1.f : 0.f}, {"UsedSessionMarker", false}, {"FirstScorableId", 0.f}, {"WasSketchy", false}}});
        if (feed.grind_completed)
            runtime_.post(challenge::Message{challenge::hash32("cMsgGrindCompleted"),
                                             {{"PlayerID", 0.f}, {"Wipedout", 0.f}, {"UsedSessionMarker", false}, {"GrindLength", feed.grind_length}, {"PathedSplineID", challenge::U64{0}}, {"LocalSplineID", challenge::U64{0}}}});
        // Trick.GetCompletedSequenceScore / grind distance: the totals of the sequence that just ended (the Own the Lot
        // accumulation and simultaneous-trick graphs read them while handling the objective message of the same tick).
        if (feed.air_completed && !feed.air_wiped) { last_air_height_ = feed.air_height; last_air_distance_ = feed.air_distance; }
        if (feed.grind_completed) last_grind_ = feed.grind_length;
        if (feed.sequence_complete) { last_sequence_score_ = feed.sequence_wiped ? 0.f : feed.sequence_score; last_sequence_grind_ = feed.sequence_grind; last_sequence_types_ = feed.sequence_types; }
        if (feed.sequence_complete)
            runtime_.post(challenge::Message{challenge::hash32("cMsgSequenceComplete"),
                                             {{"PlayerID", 0.f}, {"SequenceScore", feed.sequence_score}, {"StartVisualGameTick", sim_frame}, {"StartTick", sim_frame},
                                              {"TotalTrickCount", static_cast<float>(feed.sequence_tricks)}, {"StoredTrickCount", static_cast<float>((std::min)(feed.sequence_tricks, 4))}, // (the last four are kept, 82DA48B8)
                                              {"Wipedout", feed.sequence_wiped}, {"UsedSessionMarker", feed.sequence_marker}, {"StartSimGameTick", sim_frame}}});
        if (feed.wipeout_over) {
            bail_score_ = feed.bail_score;
            runtime_.post(challenge::Message{challenge::hash32("cMsgWipeoutOver"), {{"PlayerID", 0.f}}});
        }
        // cMsgWipeout {PlayerID, IsAPhysicsTeleport} (7BC66040): the local player bailed; after the sequence it lost (sender 82DF0878).
        const bool wiping = host_.wiping();
        if (wiping && !was_wiping_)
            runtime_.post(challenge::Message{challenge::hash32("cMsgWipeout"), {{"PlayerID", 0.f}, {"IsAPhysicsTeleport", false}}});
        was_wiping_ = wiping;
        if (feed.set_marker) runtime_.post(challenge::Message{challenge::hash32("cMsgSetMarker"), {{"PlayerID", 0.f}}});
        if (feed.use_marker) runtime_.post(challenge::Message{challenge::hash32("cMsgUseMarker"), {{"PlayerID", 0.f}}});
        // cMsgTriggerEnterCollision / cMsgTriggerExitCollision {VolumeID, PlayerID}: the leader (AI 1) reaching FTLEndVolume, the
        // skaters' bodies crossing the volumes the graph watches (82DD70E8).
        const auto* mission = host_.active_mission();
        if (host_.take_leader_arrival() && mission && mission->follow_end_volume_id)
            runtime_.post(challenge::Message{challenge::hash32("cMsgTriggerEnterCollision"), {{"VolumeID", challenge::U64{*mission->follow_end_volume_id}}, {"PlayerID", 1.f}}});
        if (mission) {
            const auto test = [&](int player, const missions::Body& at) {
                const auto from = std::exchange(last_points_.try_emplace(player, at.feet).first->second, at.feet);
                // HOST: a slow frame's ticks all find the skater at its end, so the way there is looked at too, but not that of a teleport
                const float way = std::hypot(from[0] - at.feet[0], from[1] - at.feet[1], from[2] - at.feet[2]);
                std::vector<missions::Body> bodies{at};
                for (float back = 0.3f; way < 5.f && back < way; back += 0.3f) {
                    auto& body = bodies.emplace_back(at);
                    for (auto* point : {&body.feet, &body.neck, &body.centre})
                        for (std::size_t k = 0; k < 3; ++k) (*point)[k] += (from[k] - at.feet[k]) * back / way;
                }
                for (const auto id : player_volumes_)
                    for (const auto& volume : mission->volumes) {
                        if (volume.id != id || !volume.supported) continue;
                        const bool inside = std::any_of(bodies.begin(), bodies.end(), [&](const auto& body) { return volume.overlaps(body); });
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
            test(0, host_.last_body());
            for (const auto& [player, rider] : riders_) test(player, rider);
        }
        // ---- one frame of the challenge system ----
        managers_.sync();
        managers_.update();
        show_race();
        tick_pro_run();
        tick_contest_ai();
        runtime_.timers_held = !nis_queue_.empty(); // (an Own the Lot's game goes on to its start and waits there for the scenes of its lot)
        runtime_.update();
        watch_contest_round();
        if (state_logged_ != activity_->graph.current) {
            state_logged_ = activity_->graph.current;
            std::cout << "CHALLENGE_GRAPH [" << runtime_.frame() << "] " << id_ << " state " << activity_->graph.state_name() << std::endl;
        }
        // (a clock whose timer is over stands at 00 until the graph puts it away: GetTime 82D57DE0 gives -1)
        host_.set_graph_timer(hud_timer_ && component_visible(kTimerHud) ? std::optional(seconds_of(hud_timer_).value_or(0.f)) : std::nullopt);
        if (trace_)
            if (auto rows = graph_rows(); rows != shown_rows_) {
                std::cout << "CHALLENGE_BRIDGE [" << runtime_.frame() << "] score rows:";
                for (const auto& row : rows) std::cout << " [" << row << ']';
                std::cout << std::endl;
                shown_rows_ = std::move(rows);
            }
        host_.set_graph_distance_meter(component_visible(kDistanceMeter));
        host_.set_graph_card(component_visible(kObjectiveHud));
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
            if (const auto* over = catalog_.find(id_); over && over->end_place && (type != 0 || over->end_place->when_given_up)) {
                end_place_ = over->end_place;
                end_place_->fresh_world = end_place_->fresh_world && type == 0;
            }
            std::cout << "CHALLENGE_HOST " << id_ << ": Challenge.CompleteChallenge " << (type == 2 ? "Killed" : type == 1 ? "Owned" : "Abandoned") << std::endl;
            stop();
            runtime_.update(); // the pending reset: left to the next start, it would take a new run of this challenge with it
        }
    }
    std::uint64_t state_logged_{};
};

} // namespace skate3::viewer::host
