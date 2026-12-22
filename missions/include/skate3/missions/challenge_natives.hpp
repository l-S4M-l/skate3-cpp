// SPDX-License-Identifier: GPL-3.0-only
// The natives TU3 binds into a challenge's Lua state (Lua::Module* functions, registered by name tables in the TU3 image), ported
// for the challenges Party Play runs (stategraphs skate, 1up, spot_battle, hall_of_meat). Each native says what TU3 does
// (address) and what the port does. Natives that only touch online play, AI pros, speech, telemetry or debug text are explicit
// no-ops with their TU3 result. Research: research/PARTY_PLAY.md "Natives".
//
// The HUD and results natives keep TU3's HUD data (HUDManager2 groups, LeaderboardHUDData, central message, countdown / timer,
// ABD and DPO data, the results screen rows) in ChallengeHud / ChallengeResults; the host draws them. World actions (moving a
// skater, switching the active player, fades, highlight reels, presentations) go to ChallengeGame, which posts the completion
// messages the graphs wait for.
#pragma once
#include "skate3/missions/challenge_data.hpp"
#include "skate3/missions/challenge_runtime.hpp"
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace skate3::missions {

std::uint32_t tu3_hash32(std::string_view text); // GetHashValue32 (HUD group names, location names)

struct ChallengeHud {
    struct Group {
        std::vector<int> components;   // HUD2.eHUDComponent values (CreateGroup)
        std::map<int, bool> shown;      // HUD2.Show(group, component, on)
        bool loaded = false;            // hudloaded sent
    };
    std::map<std::string, Group> groups;
    std::vector<std::string> active;    // HUDManager2::AddGroupToActive order
    struct Central {                    // the "central" HUD instance (0x82663F38 / 0x826640F0 / 0x82664038)
        std::string id;                 // HAL id (or literal) of the message
        int type = 0;                   // the int argument (HUD2.eMessageColour / message kind)
        std::array<std::string, 4> args;
        int audio = 0;                  // ShowCentralMessage's last int / Modified's bool
        enum class Kind { Plain, Modified, Custom } kind = Kind::Plain;
        int serial = 0;                 // bumps on every new message
    } central;
    bool modified_visible = false;      // ShowModifiedCentralMessage until ClearModifiedCentralMessage
    struct Countdown { int value = 0; bool on = false; int serial = 0; } countdown; // HUD2.StartCountdown -> "countdown"
    // HUD2.StartTimer 0x82850540 (R): the group's "timer" data follows the timer id and the instance becomes visible (+8 = 1);
    // HUD2.Show(group, TimerHUD (0), false) hides it again (S.K.A.T.E.'s wait_for_copy / wait_for_scoring stateexit) while the
    // ChallengeTimer itself keeps running.
    struct Timer { int timer_id = -1; bool on = false; std::string group; } timer;
    // LeaderboardHUDData (RECOVERED: Reset 0x8266A5D0, the HUD2 Leaderboard* natives 0x82851018.. and the readers 0x8265DBC8 /
    // 0x8265DFD8 / 0x8265E510): six 60-byte rows at +12, [row+0] rank, +4 int, +8 team, +12 player index, +16 / +20 floats,
    // +24 "#name" (32), +56 local / highlight, +57 ignored, +58 turn, +59 flag; +412 count, +424 variant, +556 layout, +560 dirty,
    // +562 teams, +563 show players.
    struct Row {
        std::string name = "#";
        int rank = 0;
        int value = 0;                  // LeaderboardHUDSetInt (+4)
        int team = -1;                  // +8
        int index = 0;                  // +12
        double fvalue = 0, fvalue2 = 0; // LeaderboardHUDSetFloat (+16), +20
        bool highlight = false, ignored = false, turn = false, flag = false; // +56 / +57 / +58 / +59
    };
    struct Leaderboard {
        int menu_type = 0;              // HUD2.eLeaderboardHUDMenuType (+556)
        int count = 0;                  // +412
        bool teams = false;             // +562
        bool show_players = true;       // +563
        std::vector<Row> rows;          // one per player id (six in TU3)
        std::string variant;            // LeaderboardHUDSetVariantString (+424)
        int serial = 0;                 // bumped on every change (TU3's +560 dirty byte)
        void reset() { // 0x8266A5D0
            count = 0; teams = false; show_players = true; variant.clear();
            rows.assign(6, {});
            for (int i = 0; i < 6; ++i) { rows[static_cast<std::size_t>(i)].rank = i + 1; rows[static_cast<std::size_t>(i)].index = i; }
            ++serial;
        }
    } leaderboard;
    struct SkateLetters { int letters = 0; bool on = false; bool flag = false; int serial = 0; } skate; // ShowSkateMessage
    // ABDHUDData (S.K.A.T.E.'s set / copy tricks and the already-been-done list; research/PARTY_PLAY.md section 14). RECOVERED (HUD2
    // ABDHUDRefresh* 0x82852858 / 0x828528D0 / 0x82852678, ABDHUDSetListVisible 0x82852AF0): a trick is its HAL name, the gesture of
    // its first input (gFETrickGuideGestures[TrickButtonInputs[0]]) and its spin in degrees (180 x |completed air 180s|); an empty
    // one is "#" / "none" / 0. The serials stand for the data's dirty bytes (+2352 list, +2353 set, +2354 copy, +2355 list visible)
    // that the ABD component's Update 0x826675E0 turns into the movie's states 4 / 5 / 6 / 7-8.
    struct Abd {
        struct Trick {
            std::string hal = "#", gesture = "none";
            int spin = 0;
            bool operator==(const Trick&) const = default;
        };
        Trick set, copy;
        std::vector<Trick> list;        // the already-been-done rows: one per list slot up to the item limit, "#" when empty
        bool list_visible = true;
        int list_serial = 0, set_serial = 0, copy_serial = 0, visible_serial = 0;
    } abd;
    // HUD2.Show('main', TrickDisplayHUD, on) 0x82850138: the in-game HUD group's trick display (trickdisplay2: trick text, score,
    // multiplier). S.K.A.T.E. turns it off in setup_skate and on again in complete.
    bool trick_display = true;
    // DPOHUD's data block 0 (ctor 0x8266ADA8; research/PARTY_PLAY.md section 15): the host builds the texts as 0x8266AF68 does, each
    // when its value changes after the first DPOSetParams (params_serial counts them).
    struct Dpo { std::string title = "#"; int format = 0, icon = 0; double a = 0, b = 0; int colour = 2; int params_serial = 0; } dpo;
};

struct ChallengeResults {               // FrontEnd.Results_* (the challenge results screen data, FEResults)
    bool open = false;
    int menu_type = -1, active_menu = -1;
    int players = 0;
    std::string title;
    std::vector<std::string> columns;
    struct Row { std::string name; std::vector<ChallengeValue> values; bool ignored = false; };
    std::vector<Row> rows;
    std::vector<int> end_options;       // FrontEnd.SetEndChallengeOption (eSk8BEEndMissionOptions)
    std::string dialog;                 // OpenContinueRetryDialog / OpenPressADialog: "continue_retry" / "press_a"
    int press_a_player = 0, press_a_round = 0; // OpenPressADialog(player + 1, round): FE state 32 +60 / +64 (partyplay_start)
    bool retry_allowed = false, continue_allowed = false; // OpenContinueRetryDialog(+61, +60)
};

// cSkateChallengeManager (S.K.A.T.E.'s trackers).
struct SkateTrackers {
    struct Item { int trick = -1; int player = -1; int spin = 0; bool switched = false; }; // +36 |180s|, +40 the air started switch
    std::vector<Item> already_done;     // AddTrickToAlreadyBeenDoneList
    int list_limit = 5;                 // SetAlreadyBeenDoneListItemLimit / ABDListItemLimit
    int current = -1;                   // +220
    std::optional<Item> attempt, set;   // +228 attempt item, +272 set item
};

struct ChallengeContext {
    int game_mode = 2;                  // Challenge.GameMode (0x828401D0): PartyPlay = 2
    std::string challenge_name;
    int challenge_type = -1;
    ChallengeHud hud;
    ChallengeResults results;
    SkateTrackers skate;
    bool pause_disabled = false;        // Pause.DisablePauseMenuAndBackpack
    // ChallengeHOMManager +0x2C (HOM.EnableHOMVisuals 0x82856BE8 -> 0x82569450): the Hall of Meat bail presentation (the homscoring HUD
    // on each bail, broken-bone slow motion). The activity's start (0x82568EE0, I: the name) turns it on for types 31 / 33 (Hall of Meat)
    // and off otherwise; the graphs then switch it.
    bool hom_visuals = false;
    int winner = -1, winning_team = -1; // Results.SetWinner / SetWinningTeam
    bool challenge_completed = false;   // Challenge.CompleteChallenge
    int completion = -1;                // its EActivityCompletionType
    int next_handle = 1;                // light handles for highlight / presentation / objective / indicator groups
    struct ObjectiveGroup { int player = -1; bool enabled = false; };
    std::map<int, ObjectiveGroup> objective_groups; // Objectives.MakeObjectives(playerID) groups
    std::vector<std::string> trace;     // native calls the host may log
};

// What the natives need from the game (TU3: PlayersBackEnd, GameInputManager, cChallengeTeleportManager, effects, scoring).
class ChallengeGame {
public:
    virtual ~ChallengeGame() = default;
    // PlayersBackEnd (dword_83067068, 168-byte rows: +32 name): Party Play's players, ids 0..count-1.
    virtual int player_count() const = 0;
    // ChallengeManager.SetManualsAreConnectors(on, player) 0x828443F8: that player's row byte +0x74 (its scoring's manual
    // connector rule; the game applies the local skater's).
    virtual void manuals_are_connectors(int /*player*/, bool /*on*/) {}
    virtual std::string player_name(int id) const = 0;
    // GameInputManager vt+32 / vt+40: the player whose camera / input is current (Online.GetLocalPlayerID, SwitchCamera).
    virtual int input_player() const = 0;
    virtual void set_input_player(int id) = 0;
    // ChallengeManager.SetPlayer: message 1221864495 -> PartyPlayUI 0x8289B0B8 (that player's skater and controller).
    virtual void set_active_player(int id) = 0;
    // cChallengeTeleportManager::TeleportPlayer 0x82D54C90 (AI.RepositionAI): move player `id` to a locator; the game posts
    // skaterteleportcomplete { PlayerID } (and teleporttransitionfinished after a faded one) when done. `set_local` (RepositionAI's
    // 6th argument, TeleportPlayer's last): once moved, that player becomes the local one (SetLocalIndex, and in Party Play the
    // SetPlayer message 1221864495); a faded batch does it when its queue moves (0x82D55FA8, +64).
    virtual void teleport_player(ChallengeRuntime&, int id, const std::string& locator, int pos, bool reposition_marker,
                                 double transition_seconds, bool set_local) = 0;
    // cChallengeEffectsManager::StartEffect 0x82D5BEB0: OOB / FadeIn / FadeOut / FadeOutFadeIn over `seconds`; the game posts
    // effectfinished { Effect } when it ends.
    virtual void start_effect(ChallengeRuntime&, int effect, double seconds) = 0;
    // Effects.ResetEffect 0x82D5B860 -> 0x82D5BFB0: an active slot finishes on the next update (effectfinished { Effect }).
    virtual void reset_effect(ChallengeRuntime&, int) {}
    // Challenge.OpenLoadingScreen 0x82840578 (`instant`) / CloseLoadingScreen 0x82840460: the FE fader (FrontEndManager).
    virtual void loading_screen(bool, bool) {}
    // AI.PinAI 0x8284ADC8 / UnpinAI 0x8284AF20: for a human player's skater (not a network game) the simulation broadcaster gets
    // message 2034883265 with the pin byte 1 / 0; it carries no player id (AI skaters get skater flag 0x4000000 instead).
    virtual void pin_player(int, bool) {}
    // VisualIndicators (cVisualIndicatorManager): AddIndicator 0x82D500A8 -> cVisualIndicatorGroup::AddVisualIndicator 0x82D4F720
    // (a tVisualEditorData item: 80 bytes, +0 type 0 location / 1 spline, +0x10 spline guid, +0x18 the locator, +0x20 the
    // ribbon_indicator RefSpec, +0x38 the ribbon_spline_colour RefSpec; one node per locator), RemoveIndicator 0x82D500F8 ->
    // RemoveVisualIndicator 0x82D4F7E8 (by locator / guid), DeleteGroup 0x82D50628 (every node). `group` = CreateGroup's id.
    virtual void indicator_add(int, const ChallengeValue&) {}
    virtual void indicator_remove(int, const ChallengeValue&) {}
    virtual void indicator_group_delete(int) {}
    // Challenge.GetTeleportFadeInProgress 0x828402D0: the teleport manager's transition flag (+52).
    virtual bool teleport_fade_in_progress() const { return false; }
    // Presentations / NIS / highlight reels: the game posts presentationeventgroupfinished, nischallengenotify and
    // highlightreelcomplete when they end (the port shows none yet and completes them at once).
    virtual void play_presentation(ChallengeRuntime&, int group) = 0;
    // NIS.EnterNISUsingDefinition 0x828490C8 with the challenge's tNISPlaybackDefinition (SceneName ...): an empty SceneName posts
    // nischallengenotify at once (R); otherwise the game plays the scene and posts it once the NIS has faded back.
    virtual void enter_nis(ChallengeRuntime&, const ChallengeValue& definition) = 0;
    // ChallengePresentation group:AddPresentationEvent 0x82856EE0 -> cChallengePresentationGroup::AddPresentationEvent 0x82DBB458.
    virtual void presentation_add_event(int, const ChallengeValue&) {}
    virtual void play_highlights(ChallengeRuntime&, int group) = 0;
    // Scoring (the player's PhysOut scoring data).
    virtual int hom_score(int id) const = 0;                    // Trick.GetHOMScore (+13532)
    virtual int completed_air_180s(int id) const = 0;           // Trick.GetCompletedAir180Count
    virtual double completed_sequence_score(int id) const = 0;  // Trick.GetCompletedSequenceScore
    virtual bool in_air_with_valid_launch(int id) const = 0;    // Trick.IsInAirWithValidLaunchTrick
    // Scorable table 0x820862A8 (24-byte rows): type at +0x10, name at +0x14.
    virtual int trick_type(int scorable) const = 0;
    virtual std::string trick_name(int scorable) const = 0;
    // TrickScoringSettings(trick): the scoring_trick's HAL name and the gFETrickGuideGestures name of its first input (ABDHUDData).
    virtual std::string trick_hal(int scorable) const { return trick_name(scorable); }
    virtual std::string trick_gesture(int scorable) const { (void)scorable; return "none"; }
    virtual int trick_index(int scorable) const = 0;           // TrickScoringSettings::LookupTrick
    // RECOVERED: the player's running or just-ended sequence holds this exact scorable (the trick pattern: 0x82DA2140, run by
    // ScoreHolder::AnnounceTrickEnding 0x82DA5F98 for each trick that ends; output +5764 / +5767 behind +14626 / +14629)
    virtual bool sequence_has_trick(int id, int trick) const = 0;
    virtual bool completed_air_switched(int id) const = 0;     // Trick.DidCompletedAirStartSwitched 0x8283D9A8 (output +9858)
    virtual double random(double lo, double hi) = 0;            // Sk8::IRandom::GetRandom
    virtual void session_marker(bool set) = 0;
    virtual void reset_dmos() = 0;
    virtual void hud_changed() {}                               // a HUD / results native ran (the host redraws)
};

void register_challenge_natives(ChallengeRuntime&, ChallengeGame&, ChallengeContext&);

// The screen fades of a challenge, one object per game (research/PARTY_PLAY.md section 7):
// - cChallengeEffectsManager (StartEffect 0x82D5BEB0, update 0x82D5BB80, finish 0x82D5BFB0): four 20-byte slots (OOB, FadeIn,
//   FadeOut, FadeOutFadeIn) of active / finishing / time / total / persistent / delay. Each 60 Hz update takes 1/60 off a running
//   slot and sends the fade amount: FadeIn t / T, FadeOut (T - t) / T (1 once it stays persistent), FadeOutFadeIn out over the
//   first half and in over the second. A FadeOut that runs out stays at 1 and sends effectfinished at once; the others wait 5
//   updates, then finish, and the update after that clears the slot and sends effectfinished { Effect }. Starting any effect but
//   OOB while the FadeOut stays clears it (a second FadeOut only repeats its effectfinished).
// - cChallengeTeleportManager's faded teleports (TeleportPlayer 0x82D54C90, effect listener 0x82D55940, update 0x82D55A20): a
//   transition > 0.001 s (or any teleport while one runs) is queued; the first starts FadeOut(t / 2); its effectfinished moves
//   the queue and waits 30 updates, then FadeIn(t / 2); the FadeIn's effectfinished ends the transition, moves anything queued
//   since and sends teleporttransitionfinished (a message with no fields).
// - The FE loading fader (OpenLoadingScreen 0x82840578, CloseLoadingScreen 0x82840460 -> 0x825E6BF8): open sets reason bit 1
//   and, below full, a speed of 1 (instant) or 0.04; close clears the bit and with no reason left runs it out at -0.04.
// INFERRED: the fade amount is the black over the game for that update (it is sent again every update, 0 when nothing runs);
// the fader steps once per 30 Hz FE update (as the FE blur ramp in the port) and stops at 0 / 1.
class ChallengeFades {
public:
    using Post = std::function<void(const std::string& message, ChallengeValue fields)>;
    using Move = std::function<void()>;
    void start_effect(int effect, double seconds, const Post&);
    void reset_effect(int effect);
    // true when the move waits for a transition (it runs later from update / an effect's end), false when it ran now
    bool teleport(double seconds, Move, const Post&);
    void loading_screen(bool open, bool instant);
    void open_loading_screen_now(); // the fader already black (a challenge started from the Party Play setup: INFERRED)
    void update(const Post&);       // one 60 Hz game update
    bool transition() const { return in_transition_; }
    float effect_amount() const { return amount_; }
    float loading_alpha() const { return alpha_; }
    float black() const { return 1.f - (1.f - amount_) * (1.f - alpha_); }

private:
    struct Slot { bool active = false, finishing = false, persistent = false; float time = 0, total = 0; int delay = 0; };
    void finished(int effect, const Post&);
    std::array<Slot, 4> slots_{};
    float amount_ = 0;
    bool in_transition_ = false;
    float fade_in_seconds_ = 0;
    int wait_ = 0;
    std::vector<Move> queue_;
    float alpha_ = 0, speed_ = 0, fe_carry_ = 0;
    unsigned reasons_ = 0;
    bool instant_out_ = false;
};

// The game finished a line for `player` (the ScoreModule's sequence complete): posts sequencecomplete { PlayerID, SequenceScore,
// Wipedout }, then objectivecomplete { ObjectiveGroup, ObjectiveIndex = 0 } for each enabled objective group of that player (1-Up's
// objective 1up_sequence_anywhere: kind 5, predicate `return true`, completes on every finished line). INFERRED order: TU3's
// objective manager evaluates on its own tick after the score feed.
void challenge_sequence_complete(ChallengeRuntime&, ChallengeContext&, int player, double score, bool wipedout);

// A scripted game for console runs and tests (the lab): players "Player 1".., instant teleports / effects / presentations,
// and a script of timed events (posted as the messages the graphs handle):
//   FRAME message key=value ...      e.g.  300 aircompleted PlayerID=$active FirstScorableId=12 Wipedout=0
//   FRAME hudcontinue | hudretry      (the results screen's buttons)
// `$active` is the active player, `$input` the input player.
class HeadlessPartyGame final : public ChallengeGame {
public:
    explicit HeadlessPartyGame(int players);
    void add_script_line(const std::string&);
    // Auto-play: each player acts on the graph's waiting states (skate: leave the start volume, enter the spot, land a flip
    // trick; 1up / spot_battle: score a line; hall_of_meat: bail). The k-th player from `best` on scores 5000 - 1500 k; in
    // S.K.A.T.E. `best` sets and copies every trick, the next one lands it a half turn too far (no copy), the others land another trick.
    bool auto_play = false;
    int best = 0;
    int rematches = 0;  // the end dialog answers Retry / Rematch (hudretry) this many times before Continue
    std::shared_ptr<const ChallengeDataProvider> self;
    void frame(ChallengeRuntime&, int frame);
    bool finished() const { return finished_; }
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }
    ChallengeContext* context = nullptr;

    int player_count() const override { return players_; }
    std::string player_name(int id) const override;
    int input_player() const override { return input_; }
    void set_input_player(int id) override;
    void set_active_player(int id) override;
    void teleport_player(ChallengeRuntime&, int id, const std::string& locator, int pos, bool marker, double seconds, bool set_local) override;
    void start_effect(ChallengeRuntime&, int effect, double seconds) override;
    void reset_effect(ChallengeRuntime&, int effect) override { fades_.reset_effect(effect); }
    void loading_screen(bool open, bool instant) override { fades_.loading_screen(open, instant); }
    bool teleport_fade_in_progress() const override { return fades_.transition(); }
    const ChallengeFades& fades() const { return fades_; }
    void play_presentation(ChallengeRuntime&, int group) override;
    void enter_nis(ChallengeRuntime&, const ChallengeValue&) override;
    void play_highlights(ChallengeRuntime&, int group) override;
    int hom_score(int id) const override;
    int completed_air_180s(int id) const override { const auto it = spins_.find(id); return it == spins_.end() ? 0 : it->second; }
    double completed_sequence_score(int id) const override { const auto it = seq_.find(id); return it == seq_.end() ? 0 : it->second; }
    bool in_air_with_valid_launch(int) const override { return false; }
    int trick_type(int scorable) const override;
    std::string trick_name(int scorable) const override;
    int trick_index(int scorable) const override { return scorable; }
    bool sequence_has_trick(int id, int trick) const override { const auto it = last_trick_.find(id); return it != last_trick_.end() && it->second == trick; }
    bool completed_air_switched(int) const override { return false; }
    double random(double lo, double hi) override;
    void session_marker(bool) override {}
    void reset_dmos() override {}
    void hud_changed() override;

private:
    struct Event { int frame; std::string message; std::vector<std::pair<std::string, std::string>> fields; };
    int players_ = 2, input_ = 0, active_ = 0;
    std::vector<Event> script_;
    std::vector<std::pair<int, std::pair<std::string, ChallengeValue>>> delayed_; // frames left, message
    std::map<int, int> hom_;
    std::map<int, int> last_trick_, spins_;            // each player's landed trick and its half turns
    std::map<int, std::string> at_;                    // the locator each player stands at ("" once the player skates off)
    std::map<int, std::pair<std::uint64_t, std::string>> teleported_; // each player's last teleport: graph state entry, locator
    ChallengeFades fades_;                             // TU3's effects / faded teleports / loading fader
    std::uint32_t seed_ = 12345;
    bool finished_ = false;
    int frame_ = 0;
    std::vector<std::string> log_;
    int last_central_ = 0;
    int dialog_frames_ = 0;
    std::map<int, double> seq_;
    std::string policy_state_;
    int policy_frames_ = 0, set_trick_ = 10;
    void policy(ChallengeRuntime&);
};

// One Party Play event played by auto-players from its first state to CompleteChallenge.
struct HeadlessResult {
    int end = -1, errors = 0;           // the frame it ended at (-1: not within `frames`), script errors and missing natives
    std::string state, first_error;
    std::vector<int> places, letters;   // the results screen's rows by player
};
HeadlessResult play_headless(const ChallengeDatabase&, const ChallengeDatabase::Challenge&, int players, int best, int frames);

} // namespace skate3::missions
