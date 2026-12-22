// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace skate3::missions {
using Point = std::array<float,3>;
struct Volume {
    std::uint64_t id{};
    std::string name, unsupported_reason;
    bool supported{};
    Point center{}, half{};
    std::array<Point,3> axes{};
    bool contains(Point point) const; // HOST point-in-authored-box, not native skater overlap.
    // HOST stand-in for the native skater/trigger overlap (TriggerEnterMsg 0x82C74290 comes from the physics trigger, not a point):
    // a vertical capsule of `radius` from `below` under to `above` over the tracked point, swept from `from` to `to`. PROVISIONAL
    // sizes. Thin authored volumes (photo_univ_05_volume_1 is a 0.4 m slab) are missed by a per-tick point test.
    bool overlaps(Point from, Point to, float radius, float below, float above) const;
    // ==== career story ==== an oriented box (centre, unit axes, half extents) touching this volume (separating axis test).
    // Terrain.IsInVolume (adapter 0x8255D768, RECOVERED in isinvolume-report.md): a piece is in the volume when its local AABB's
    // world centre is inside (82DD87A8) or the AABB box overlaps the volume's shape (82DD8498, eps 0).
    bool overlaps_box(Point box_center, const std::array<Point,3>& box_axes, Point box_half) const;
};
// The TU3 objective constructor defaults its HUD row type to checkbox (1), then clears it to
// fraction/value (0) when the authored challenge_objective Int16 field exceeds 1.
// Sk8::Challenge::tChallengePresentationEvent (16 bytes: eventType, two string-pool arguments). S3MIS020 resolves the two
// argument words to their pool strings ("" for the null word 16). RECOVERED candidate enum values used by the career chain:
// 3 SpeechNoWait (speaker, line), 4 Wait, 20 ShowTutorialCalloutHUD (arg2 = HAL text id), 21 HideTutorialCalloutHUD; types
// above Count (38) carry no recovered name (audit 2026-11-08).
struct PresentationEvent { std::uint32_t type{}; std::string arg1, arg2; };
// A hint callback (class challenge_failure_objective, listed by the objective's attrib ECAEB8E619A68AF3, which the
// cChallengeObjective ctor 0x82C726E8 puts in its hint list): cChallengeObjective::ExecuteHintObjectives 0x82C755B8 runs them in
// order with the objective's own `vars` (PersistentDataSerializer::PushVars by objective key) and the first that returns true
// starts its presentation events (callout / speech). RECOVERED: a hint never fails the objective.
struct HintObjective { std::string name, source; std::vector<PresentationEvent> events; };
struct Objective { std::string id, name, label_hint, source, source_record; bool checkbox_row{true}; std::optional<std::uint32_t> trigger_activation_mode;
    // RECOVERED: which messages evaluate the objective (field D4965ED3BD43EC44, bit n = its byte n, matched in TU3 0x82C6FBB8). 11 is not
    // read, 3 is ChallengeCompleteForObjectives. nullopt or 0 (the packed bundles; TU3's default): evaluated every tick (HOST).
    static constexpr std::uint32_t on_wipeout_over=1u<<0,on_sequence=1u<<1,on_volume=1u<<2,on_completion=1u<<4,on_marker=1u<<5,on_board_change=1u<<7,
        on_air=1u<<9,on_grind=1u<<10,every_tick=1u<<12,in_wipeout=1u<<13;
    std::optional<std::uint32_t> evaluation_triggers;
    std::optional<bool> display_in_hud;             // S3MIS020: challenge_objective DisplayInHUD when authored
    bool hints_first{};                               // S3MIS020: attrib B053106604767956 (DoFullCompletionTest 0x82C752A8 order)
    std::vector<PresentationEvent> activation_events; // S3MIS020: ActivationEvents (E73C9CF0F75A6FCD), started when the objective activates
    std::vector<HintObjective> hints;                // S3MIS020: hint callbacks (ECAEB8E619A68AF3)
    // S3MIS020: FailureObjectives (40D40861DD9A6CC6): inline handlers; `text` = the failure HAL id (slot 12), often empty.
    struct Failure { std::string name, source, text; std::vector<PresentationEvent> events; };
    std::vector<Failure> failures; }; // the records of B69AF085F7A6D275 first (`events` theirs), then the inline FailureObjectives, as 0x82C75490 runs them
struct Mission {
    std::string id, title, description, family, district;
    std::optional<float> follow_max_distance_meters;
    // challenge_local_data fields retained from the user's retail db.big export.
    // Values are optional because different challenge families do not author every FTL field.
    std::optional<float> countdown_delay_seconds, team_introduction_delay_seconds;
    std::optional<float> out_of_bounds_seconds, replay_wait_seconds;
    bool spawn_offboard{}, reset_ai_lines_on_bail{}, reset_ai_lines_on_session_marker{};
    bool reset_objectives_on_session_marker{};
    std::string central_complete, central_failed, central_return_to_area, central_team_indication;
    std::string audio_player_restart, audio_player_failed, audio_player_quit, audio_player_succeed, audio_player_won;
    std::uint32_t challenge_type=0xffffffffu;
    std::vector<std::string> map_tags;
    struct SpotRequirements { float own{},kill{}; };
    std::optional<SpotRequirements> spot;
    float signup_half_extent{}; // Original global field8022BA64CB8E431D (native bbox generation).
    std::optional<std::array<float,16>> start;
    std::string signup_district; // where `start` is when that is not the challenge's own world (the Stadium contest: in University), else empty
    const std::string& start_district() const { return signup_district.empty() ? district : signup_district; }
    std::optional<std::array<float,16>> challenge_start;
    // S3MIS015: second authored mission-start spawn slot (FTL AI leader).
    std::optional<std::array<float,16>> leader_start;
    // ==== career story ==== every position slot of the challenge's start locator (run-time catalogue only, not serialized):
    // slot n is where AI.RepositionAI / SpawnAIAtLocation puts skater n (0 the player; a race's opponents 1..).
    std::vector<std::array<float,16>> start_slots;
    // ==== career story ==== every locator of the challenge's missions.big group by lower-case name: its position slots (a
    // locator without slots: itself). AI.RepositionAI(id, location, position) places an AI skater at slot `position` (the
    // contests' round start / wait locators, the races' start grid). Run-time catalogue only.
    std::map<std::string,std::vector<std::array<float,16>>> locator_slots;
    struct EndpointIndicator {
        std::uint64_t spline_guid;
        std::array<float,16> transform;
    };
    std::optional<EndpointIndicator> endpoint_indicator;
    // S3MIS016: every objective's spline VisualIndicators (ribbon_indicator / ribbon_spline, e.g. the glowing grind
    // spline of film_univ_05). `objective` indexes `objectives`.
    struct SplineIndicator { std::uint32_t objective{}; std::uint32_t source{}; /* 0: visual_indicators_sk82 shape at a locator; 1: world-space spline in the challenge arena (grind highlight) */ std::uint64_t spline_guid{}; std::array<float,16> transform{};
        std::vector<std::array<std::array<float,4>,4>> segments; /* source 1: the arena cubic (a,b,c,d), world space */
        std::uint64_t ribbon_indicator{}; /* ==== career story ==== source 0: the ribbon_indicator collection key (its style and shape) */ };
    std::vector<SplineIndicator> spline_indicators;
    // ==== career story ==== `objective` of a contest round's indicator: kRoundIndicator + the round's number (1-based)
    static constexpr std::uint32_t kRoundIndicator = 0x10000u;
    // ==== career story ==== `objective` of the challenge's own VisualIndicators (its local / global data field; race_shared adds
    // them in setup_heat: VisualIndicators.AddIndicator(group, self.VisualIndicators[i])), shown while the graph has them up
    static constexpr std::uint32_t kChallengeIndicator = 0x20000u;
    // S3MIS013: challenge global data SignupCameraLocation / SignupCameraDirection / SignupCameraFOV (degrees), present
    // when SignupCameraEnabled (field names RECOVERED by attrib hash: B4F74CB7A94FC13B, D94A3802549310F3, 9BAF23F097645AB2,
    // A972EAEFC6C106B6).
    struct SignupCamera { std::array<float,3> location{}, direction{}; float fov_degrees{}; };
    std::optional<SignupCamera> signup_camera;
    // S3MIS014: challenge_local_data.FTLEndVolume reference, recovered from the retail vault.
    std::optional<std::uint64_t> follow_end_volume_id;
    std::vector<Volume> volumes;
    std::vector<Objective> objectives;
    std::vector<std::uint32_t> owned_objectives;
    // S3MIS021: retail challenge_objectives_group members and PointRequirement.
    struct ObjectiveGroup {
        std::vector<std::uint32_t> objectives;
        std::uint32_t point_requirement{};
    };
    std::uint32_t owned_point_requirement{};
    // ==== film and photo ==== the unique trick group (local field 70DB0D8920D16EFE, a challenge_trick_group key; 0: none). TU3 lists the
    // tricks of it the group's landed sequences brought, each once (0x82C6DBEC). Run-time catalogue only.
    std::uint64_t unique_trick_group{};
    std::vector<ObjectiveGroup> killed_it_groups;
    // v9: a `teleports` challenge (ChallengeType 45) moves the skater to TeleportExitLocation: a world (collection name, e.g.
    // dist_megapark_full, and its WorldStream) and a locator of that world; entered through the TeleporterTrigger volume.
    struct TeleportExit { std::string world, stream, locator; std::array<float,16> transform{}; std::uint64_t volume{}; std::string title_id; }; // title_id: the text key its yes/no popup shows
    std::optional<TeleportExit> teleport;
    // S3MIS020: the challenge's world collection (e.g. dist_startpark_progression: the park layout its stream is entered as) and
    // challenges.ObjectiveFlow {type, count} (RECOVERED 82C5FEE0 / 82C6D168: 0 = every objective active at the start,
    // 1 = the first `count` unfinished objectives active and the rest disabled, re-run after every objective completes).
    std::string world;
    std::string asset_group; // S3MIS020: the missions.big group of its placed props (tut_univ_01 for film_univ_09; INFERRED from the Location locator)
    // ==== career story ==== challenge hulls (run-time catalogue only): the missions.big groups the challenge loads with
    // itself (global field 876BF0819AA58858, tRequiredChallengeHull: its own group first, then an extra props hull), lower
    // case. A contest's per-round props are asked for by its graph (ChallengeAsset.LoadAdditionalChallengeHull).
    std::vector<std::string> required_hulls;
    std::uint32_t flow_type{0}, flow_count{1};
    // ==== career story ==== Own the Lot (run-time catalogue only, not serialized): a lot's OnlineFreeSkateActivities (the keys of
    // its activities' `challenges` records, the hash of their ids, in the lot's order) and an activity's parent lot (global
    // field 9233A3E52805D3FC).
    std::vector<std::uint64_t> lot_activity_keys;
    std::uint64_t lot_parent_key{};
    // owned_objectives is the list the retail graph groups itself (Objectives / ObjectivesSolo: Own the Lot activities, 1-Ups),
    // not an ObjectivesOwned group: only the retail graph can run such a challenge.
    bool graph_group{};
    // ==== career story ==== an Own the Spot's OTSTriggerBoundary (C2A054ABF59E414C): the trigger volume whose first visit
    // discovers the spot (TU3 cChallengeOtsDiscoveryManager 0x8255BD38). Run-time catalogue only, not serialized.
    std::optional<std::uint64_t> spot_trigger_volume_id;
};
struct MapFilter { std::string id,label,helper,source; };
struct MapLocation { std::string id,title,description,locator; std::array<float,16> transform{}; };
struct MapDistrict { std::string world,title,helper; std::vector<MapLocation> locations; };
struct ProgressionOperation { std::string method,target; };
// Observatory::tObservatoryTrigger (RECOVERED 82C1CA48; research/SAVE_CAREER.md 3.1): kind 2 = challenge ids[0] completed at any tier,
// kind 1 = at least `value` of the progression_group members `ids` completed, kinds 0/4/5 = RewardData board sales / lifetime cash /
// cash balance >= value (not ported: never satisfied), 3 = fired by script only (never satisfied by evaluation), > 5 = always holds.
struct ObservatoryTrigger { std::uint32_t kind{}; std::uint64_t value{}; std::vector<std::string> ids; };
struct CompletionAction {
    std::string id,mission,source;
    std::vector<ProgressionOperation> operations;
    std::vector<ObservatoryTrigger> triggers; // S3MIS022; older bundles: one kind-2 trigger on `mission`
};
class Catalog {
public:
    static Catalog read(const std::filesystem::path&);
    const Mission* find(std::string_view id) const;
    std::string district;
    unsigned format_version{}; // S3MISnnn
    std::vector<Mission> missions;
    std::vector<MapLocation> locations;
    std::vector<MapFilter> map_filters;
    std::string location_category_title;
    std::vector<MapDistrict> map_districts; // v8: Locations tab districts in the retail listing order
    std::vector<ProgressionOperation> career_start;
    std::vector<CompletionAction> completion_actions;
};
// Original startup calls and the supported single-completion Observatory actions.
// Only an authoritative completion event may advance this state; signup and
// objective-probe booleans are deliberately not completion events.
class CareerProgression {
public:
    explicit CareerProgression(const Catalog&);
    // Value-only session state: never retain pointers into a previous district's catalog.
    struct Snapshot { std::set<std::string> available,completed,actions,fired; };
    Snapshot snapshot() const { return {available_,completed_,actions_,fired_}; }
    void restore(const Snapshot& state) { available_=state.available; completed_=state.completed; actions_=state.actions; fired_=state.fired; }
    bool available(std::string_view) const;
    bool completed(std::string_view) const;
    bool complete(std::string_view);
    // Observatory::RewardData totals (RECOVERED 82C1DA68: board sales = tuples 0+1+2+3, cash balance = tuple 4, lifetime cash = tuple 5),
    // read by trigger kinds 0 / 5 / 4. The host feeds them from SKATER.P after its payouts (82C1C2A0 / 82C1C498 re-evaluate).
    void set_reward_totals(std::uint64_t board_sales,std::uint64_t cash,std::uint64_t lifetime_cash){board_sales_=board_sales;cash_=cash;lifetime_cash_=lifetime_cash;}
    // 82C1C178: every activated, unfired action whose triggers hold now fires (its operations apply); true when one did.
    bool evaluate();
    // SignUp.SetAutoSignUp from a completion action: the challenge whose sign-up opens next, taken once.
    std::optional<std::string> pending_auto_signup() const { return auto_signup_; }
    std::optional<std::string> take_auto_signup() { auto s = std::move(auto_signup_); auto_signup_.reset(); return s; }
    // Unlock.UnlockProgressionReward targets applied so far (not ported: the reward unlock itself), drained by the host's log.
    std::vector<std::string> take_rewards() { return std::exchange(rewards_, {}); }
private:
    std::vector<std::string> rewards_;
    std::optional<std::string> auto_signup_;
    const Catalog& catalog_;
    std::set<std::string> available_,completed_,actions_,fired_;
    std::uint64_t board_sales_{},cash_{},lifetime_cash_{};
    void apply(const std::vector<ProgressionOperation>&);
    bool satisfied(const CompletionAction&) const;
};
// Missing telemetry is an explicit gap, not false/success. Producers must supply
// semantic gameplay events, not infer scores/trick groups from controller buttons.
// A native's value; the map is a Lua table of numbers (Terrain.GetTintColour {r,g,b,a}, WorldScripting.GetSharedVars).
using NativeValue = std::variant<std::monostate, bool, double, std::string, std::map<std::string, double>>;
// ==== film and photo ==== what the player's scoring finished this tick. A TU3 objective keeps its own history of it while it is Active
// (cChallengeObjective: tricks +3104 by 0x82C74A20, air +1128..+1140 by 0x82C74738, grinds +1148..+1160 by 0x82C74528, sequence +696 by
// 0x82C6DB50), so the runtime does when the host gives these; else the frame-wide sets and `values` answer.
struct ScoringEvents {
    struct Trick { std::string name; std::set<std::string> groups; };
    struct Air { double height{}, spin_degrees{}, body_flips{}; };
    std::vector<Trick> tricks;
    std::optional<Air> air;
    std::optional<double> grind_length, sequence_score; // a grind that ended; a landed sequence's points
    bool board_change{};                                // stepped off or on the board
};
struct Frame {
    Point position{};
    std::optional<ScoringEvents> scoring;
    std::optional<bool> in_sequence, sequence_completed, went_off_board, wiping_out, used_session_marker;
    std::optional<std::set<std::string>> trick_groups, trick_groups_this_frame;
    // Sequence-activated objectives have a fresh trick history when their sequence begins.
    std::optional<std::set<std::string>> sequence_trick_groups, sequence_tricks;
    // Leader.GetDistanceToSkater / GetDistanceToNearestAISkater (follow-the-leader): need a leader AI skater.
    std::optional<float> distance_to_leader, distance_to_nearest_ai_skater;
    // Further natives by "Module.Function" (S2 objective_natives.rs names): a present entry is the native's
    // value; an absent one stays missing telemetry. `values` answer no-argument natives (booleans as 0/1, listed
    // in `booleans`); `memberships` answer one-string-argument natives such as Tricks.DidSpecificTrick(name).
    std::map<std::string, double> values;
    std::set<std::string> booleans;
    std::map<std::string, std::set<std::string>> memberships;
    // ObjectiveSessionMarker.JustSetSessionMarker: the player set a session marker this tick (cMsgSetMarker).
    std::optional<bool> set_session_marker;
    // Host natives with arguments, by "Module.Function" (DMOs / Dmo / ObjectDropper / Terrain / WorldScripting /
    // Grind.IsGrindingGUID): the value, or nullopt when the host has no producer (missing telemetry, the predicate errors).
    std::function<std::optional<NativeValue>(std::string_view, const std::vector<NativeValue>&)> host;
};
struct PredicateResult {
    std::string objective;
    std::optional<bool> value;
    std::string error;
    bool hint{}; // a hint callback's result (`objective` is the hint's name)
};
// cChallengeObjective status (eObjectiveStatus, RECOVERED values; HUD mapping in MISSION_SYSTEM_AUDIT 2026-11-10).
enum class ObjectiveStatus : std::uint32_t { disabled = 1, enabled = 2, active = 4, complete = 8, failed = 16 };
// A presentation event a running objective started: its activation events, or a hint whose callback returned true.
struct RuntimeEvent { std::string objective, source; PresentationEvent event; };
// RuntimeEvent::event.type of an objective failure (HOST marker, outside the presentation enum): arg2 = the failure HAL text.
inline constexpr std::uint32_t kObjectiveFailedEvent = 0xFFFFFFFFu;
// ==== career story ==== a finished sequence was banked but the group's point requirement is not met (TU3
// EvaluateCompletionObjetive posts cMsgDidNotGetEnoughPoints: the points objective is the only one left incomplete).
inline constexpr std::uint32_t kNotEnoughPointsEvent = 0xFFFFFFFEu;
PredicateResult evaluate_map_filter(const Mission&,const MapFilter&);
class ObjectiveRuntime {
public:
    explicit ObjectiveRuntime(const Mission&);
    ~ObjectiveRuntime();
    ObjectiveRuntime(ObjectiveRuntime&&) noexcept;
    ObjectiveRuntime& operator=(ObjectiveRuntime&&) noexcept;
    ObjectiveRuntime(const ObjectiveRuntime&)=delete;
    ObjectiveRuntime& operator=(const ObjectiveRuntime&)=delete;
    std::vector<PredicateResult> update(const Frame&);
    void reset();
    const Mission& mission() const;
    // Leader.AddFollowIndicator(n) / RemoveFollowIndicator(n) requests made by the objective scripts (host side
    // effect: the follow trail toward the leader). Empty when no indicator is requested.
    std::optional<int> follow_indicator() const;
    // ObjectiveGameInfo.SetFractionValue(n): the HUD fraction numerator the scripts publish (host side effect).
    std::optional<int> fraction_value() const;
    // The objective group (ObjectivesOwned, or a tutorial's Objectives list) with each objective's status, driven by the
    // challenge's ObjectiveFlow exactly as cChallengeObjectiveGroup::ActivateObjectives 0x82C6D168 (run at the start and after
    // every completion, OnObjectiveCompleted 0x82C6F7D8).
    ObjectiveStatus status(std::size_t objective, bool killed_it = false) const;
    bool group_complete() const;
    bool killed_it_complete() const;
    // Presentation events started since the last call (activation events, hint callbacks that returned true).
    std::vector<RuntimeEvent> take_events();
    // Side-effect requests the scripts made to the host (ObjectDropper.SetCatalogFilter, Terrain.Lock ...), by "Module.Function"
    // with their arguments, drained by the host.
    std::vector<std::pair<std::string, std::vector<NativeValue>>> take_requests();
    // HOST test hook (TU3's debug Lua binding Objectives.ForceObjectiveComplete 0x82C61838 / cChallengeObjectiveGroup::ForceComplete
    // 0x82C6F8C0): completes the first evaluable objective of the group, then re-runs the flow. False when none is left.
    bool force_next(bool killed_it = false);
    // tutorials challenge_running/objectivefailed (e4473d6f): Objectives.ResetObjective(group, index, true, false) - the failed objective
    // is made live again (its vars are kept: INFERRED meaning of the flags).
    void reset_objective(std::size_t objective);
    // ==== career story ==== group-level access for the retail challenge state graphs (challenge::Managers): group 0 is the
    // Owned group, 1.. are the Kill It groups in the mission's order (a group without objectives is skipped). `objective`
    // indexes Mission::objectives.
    std::size_t group_count() const;
    const std::vector<std::uint32_t>& group_objectives(std::size_t group) const; // the group's objectives, authored order
    ObjectiveStatus group_status(std::size_t group, std::size_t objective) const;
    // cChallengeObjective::SetObjectiveStatus as the natives use it (ForceComplete, FailAllObjectiveStatus,
    // ActivateChallengeStartObjectives): the status is set; a completion runs the group's flow again.
    void set_group_status(std::size_t group, std::size_t objective, ObjectiveStatus status);
    void reset_group(std::size_t group);                     // cChallengeObjectiveGroup::ResetObjectives 0x82C6F430
    void set_group_evaluation(std::size_t group, bool on);   // Objectives.SetEvaluationStatus: off = the group's scripts do not run
    double group_points(std::size_t group) const;            // the points the group accumulated since its last reset (Objectives.GetAccumulatedPoints)
    void add_group_points(std::size_t group, double points); // test hook: a banked score
    void set_group_point_requirement(std::size_t group, std::uint32_t points); // Objectives.ChangeObjectivePointsRequirement
    std::vector<RuntimeEvent> take_group_events(std::size_t group);
    // ==== film and photo ==== Objectives.AddLastUniqueTrickToList 0x82C61900: the trick the last landed sequence brought joins the
    // group's list of unique tricks; returns the list's size.
    std::size_t add_last_unique_trick(std::size_t group);
    std::vector<std::string> unique_tricks(std::size_t group) const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace skate3::missions
