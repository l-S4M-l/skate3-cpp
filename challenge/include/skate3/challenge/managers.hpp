// SPDX-License-Identifier: GPL-3.0-only
// The managers behind the challenge natives (TU3's sub-controllers: cChallengeObjectivesManager, HUDManager2 groups,
// cChallengePresentationDirector, cHighlightReelManager, ChallengeAIManager's player slots ...), as far as the scripts
// can observe them: the handles they hand out, the state the natives read back, and the messages that tell a graph
// something finished. What the game SHOWS or DOES for a request is the host's (the deck viewer); without a host every
// request completes at once, which is how skate3_challenge_run runs a challenge headless.
// Evidence per native: trace notes tu3-natives-{ui,objectives,actors,presentation}.md (career-story session), summarised
// in research/CAREER_STORY.md.
#pragma once
#include "skate3/challenge/runtime.hpp"
#include "skate3/missions/runtime.hpp"
#include <array>
#include <deque>
#include <span>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::challenge {

// A native call handed to the host after the library did TU3's own bookkeeping for it.
struct Request {
    std::string name;            // "HUD2.ShowCentralMessage"
    std::vector<Value> args;     // in Lua order; a `self` argument is dropped (see `activity`), a table becomes `list`
    std::vector<float> list;     // the numbers of a table argument (HUD2.CreateGroup's component list)
    Activity* activity{};        // the activity the call belongs to
};

class Host {
public:
    virtual ~Host() = default;
    // Do / show it. Called from inside the Lua handler.
    virtual void request(const Request&) {}
    // A value only the game knows ("FollowTheLeader.GetDistance", "Entity.DoesSkaterExist" ...); nullopt = the game has no
    // answer, the native then returns what TU3 returns when there is nothing (documented at each native).
    virtual std::optional<Value> query(const Request&) { return std::nullopt; }
    // Whether something the library waits for has finished: "hud:<group>" loaded, "presentation:<n>", "reel:<n>",
    // "teleport". Default: finished at once.
    virtual bool finished(std::string_view) { return true; }
};

// Flow.eObjectiveStatus
enum class ObjectiveState : int { disabled = 1, enabled = 2, active = 4, complete = 8, failed = 16 };

struct ObjectiveItem {
    assets::ChallengeDb::Ref record; // challenge_objective (empty for the points objective)
    ObjectiveState state{ObjectiveState::disabled};
    bool points{};                   // the group's points objective
    int mission_index{-1};           // its index in the catalogue Mission::objectives when the group is evaluated
    float accumulated{};             // objective +0x2BC: points of the last sequence
};

// cChallengeObjectiveGroup; a script holds it as a lightuserdata of its address, and the same address is the
// ObjectiveGroup field of every objective message.
struct ObjectiveGroup {
    Activity* activity{};
    int player{-1};
    std::vector<ObjectiveItem> objectives;
    int flow_type{0}, flow_count{1}; // challenges.ObjectiveFlow: 0 = all, 2 = the first `count`, else sequential until `count` succeeded
    int points_requirement{};
    bool evaluate{true};             // Objectives.SetEvaluationStatus
    std::vector<std::uint64_t> unique_tricks;
    // The challenge's own objective predicates (missions::ObjectiveRuntime over the catalogue Mission) when the group is
    // evaluated: then the runtime owns the statuses and this group mirrors them.
    missions::ObjectiveRuntime* runtime{};
    std::size_t runtime_group{};
    std::string failure_text;        // the HAL text of the last failure objective that fired
};

class Managers {
public:
    Managers(Runtime& runtime, Host* host = nullptr);
    ~Managers();
    Managers(const Managers&) = delete;
    Managers& operator=(const Managers&) = delete;

    // Once per sim frame, before Runtime::update: posts what finished (HUD groups loaded, presentation groups, teleports).
    void update();
    // The mission catalogue (challenge::build_retail_catalog) the objective predicates come from. With it, an objective
    // group made for a challenge is evaluated by the challenge's own Lua predicates (missions::ObjectiveRuntime: flow,
    // hints, failure objectives, sequence gating); without it objectives only complete when forced.
    void set_catalog(const missions::Catalog* catalog) { catalog_ = catalog; }
    // Once per sim frame, before update(): runs the predicates of every evaluated group on this frame's gameplay telemetry
    // and posts what changed (objectiveactivate / objectivecomplete / allobjectivecomplete / objectivefailed, all queued).
    void evaluate(const missions::Frame& frame);
    // The game already runs the challenge's predicates itself (the deck viewer's MissionHost steps a
    // missions::ObjectiveRuntime with the real telemetry): objective groups of `activity` are backed by THAT runtime
    // (not owned here, not stepped by evaluate) and `sync()` is called after the game stepped it.
    void adopt(Activity& activity, missions::ObjectiveRuntime* external);
    // After the game stepped its adopted runtimes: their events and status changes are posted, as evaluate() does.
    void sync();
    // ShutdownActivity (the pending reset of a completed / terminated activity): its groups, handles and predicates go.
    void shutdown(Activity& activity);

    // ---- objectives (cChallengeObjectiveGroup) -----------------------------------------------------------------
    const std::vector<std::unique_ptr<ObjectiveGroup>>& groups() const { return groups_; }
    ObjectiveGroup* group(const void* handle) const;        // nullptr for a stale handle (TU3: a dangling pointer)
    // ActivateObjectives 0x82C6D168: Disabled -> Active per the flow; posts objectiveactivate for each.
    void activate(ObjectiveGroup& group);
    // ForceComplete 0x82C6F8C0 / an objective that completed by evaluation: Complete, objectivecomplete (queued), then
    // OnObjectiveCompleted 0x82C6F7D8: allobjectivecomplete when every objective is Complete, and the flow runs again.
    void complete(ObjectiveGroup& group, int index, bool requires_highlight = false);
    // EvaluateCompletionObjetive's failure path: objectivefailed {ObjectiveGroup, ObjectiveIndex, FailedIndex} (queued).
    void fail(ObjectiveGroup& group, int index, int failed_index);

    // ---- what the host reads -------------------------------------------------------------------------------------
    struct HudGroup { std::string name; std::vector<int> components; Activity* activity{}; bool announced{}; };
    const std::vector<HudGroup>& hud_groups() const { return hud_groups_; }
    // FrontEnd.Results_* / SetEndChallengeOption: the end screen the script set up before OpenContinueRetryDialog.
    struct Results {
        int group_type{}, menu_type{}, players{};
        std::string title;
        std::vector<std::string> columns;
        std::vector<int> end_options; // by slot; FrontEnd.eSk8BEEndMissionOptions
    };
    const Results& results() const { return results_; }
    bool pinned(int player) const { return player >= 0 && player < 7 && pinned_[player]; }
    // cChallengeRaceManager's per-racer record (tPlayerRaceInfo), as the Race natives write it.
    struct Racer {
        int id{};
        bool flag{};          // AddPlayerToRace's bool: the racer counts in the live Killed It time (the scripts: the local player)
        int team{-1};         // 0-based; -1 = none
        float estimated{}, finish_time{-1.f};
        int timer{-1}, leg{}, gate{};
        bool finished{}, disconnected{};
    };
    const std::map<int, Racer>& racers() const { return racers_; }
    bool race_active() const { return race_active_; }
    // ChallengeStatus.Get / SetHighScore (by challenge name; 0 when absent) and Discovery.Get / SetDiscoveryStatus: the
    // host loads them from the save and stores them back.
    std::map<std::string, float, std::less<>> high_scores;
    std::map<std::string, int, std::less<>> discovery;

private:
    Runtime& runtime_;
    Host* host_;
    Host fallback_;
    std::vector<std::unique_ptr<ObjectiveGroup>> groups_;
    std::vector<HudGroup> hud_groups_;
    Results results_;
    bool pinned_[7]{};
    bool spawned_[7]{};
    std::map<int, std::string> team_names_;
    std::map<int, Racer> racers_;
    bool race_active_{};
    std::uint32_t random_state_{0x12345678u};
    // ==== career story ==== a tNISPlaybackDefinition read out of a record (64 bytes: +0 the scene name, +6
    // UseLocationOverride, +0x10 position, +0x20 direction): the objective's HighlightDefinition (field 928F9D693922D585,
    // 144 bytes: +16 the success definition, +80 the failure one) names the scene a highlight plays (the photo challenges'
    // photo scene) and where.
    struct PlaybackScene { std::string scene; bool located{}; std::array<float, 6> where{}; };
    static PlaybackScene playback_scene(std::span<const std::uint8_t> raw, std::span<const std::uint8_t> heap, std::size_t at);
    std::deque<PlaybackScene> photo_defs_; // the definitions handed to the graph (Objectives.GetObjectiveNISPlaybackDefinition)
    struct Handle { int kind{}; int id{}; Activity* activity{}; std::vector<const void*> events; std::vector<int> pins; bool started{};
                    std::vector<std::pair<int, PlaybackScene>> scenes; }; // (a reel: pin -> its highlight's scene)
    std::deque<std::unique_ptr<Handle>> handles_; // highlight groups, presentation groups, indicator groups
    std::vector<Handle*> running_presentations_, running_reels_;
    int next_id_{}, next_pin_{};
    std::vector<int> teleports_pending_, spawns_pending_; // player slots
    bool nis_running_{};
    bool reel_scene_held_{}; // a reel's scene was played by the game and may still be held (the photo under its picker): NIS.KillNIS reaches the game
    int effects_[4]{}; // cChallengeEffectsManager slots (OOB, FadeIn, FadeOut, FadeOutFadeIn): frames left

    const missions::Catalog* catalog_{};
    std::map<Activity*, std::unique_ptr<missions::ObjectiveRuntime>> runtimes_;
    std::map<Activity*, missions::ObjectiveRuntime*> adopted_;
    void sync_groups();
    void attach(ObjectiveGroup& group);
    void mirror(ObjectiveGroup& group);
    bool requires_highlight(const ObjectiveItem& objective) const;
    Host& host() { return host_ ? *host_ : fallback_; }
    Handle* make_handle(int kind, Activity* activity);
    Handle* handle(const void* pointer, int kind) const;
    void bind_objectives();
    void bind_hud();
    void bind_presentation();
    void bind_actors();
    void bind_misc();
    void bind_modes();
    void forward(std::string_view module, std::string_view name);
    Request make_request(std::string_view name, Call& call) const;
};

} // namespace skate3::challenge
