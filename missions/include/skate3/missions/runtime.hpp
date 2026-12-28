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
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace skate3::missions {
using Point = std::array<float,3>;
// A skater as the trigger volumes meet them (TriggerVolumeUtils::GenerateTesterVolume 82DD80B8, RECOVERED): a cylinder of 0.34 m radius on
// the line from the feet through the centre of mass, from 2 cm under the feet to 8 cm more than the neck is away from them.
struct Body {
    Point feet{},neck{},centre{}; // the skeleton's root (after a fall the middle between the toes), Neck1, the centre of mass
    Body()=default;
    Body(Point at):feet(at),neck{at[0],at[1]+1.45f,at[2]},centre{at[0],at[1]+.9f,at[2]}{} // HOST: somebody who stands there
};
struct Volume {
    std::uint64_t id{};
    std::string name, unsupported_reason;
    bool supported{};
    Point center{}, half{};
    std::array<Point,3> axes{};
    bool contains(Point point) const; // HOST point-in-authored-box, not native skater overlap.
    bool overlaps(const Body&) const; // the test behind cMsgTriggerEnterCollision / ExitCollision (82DD70E8), once per tick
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
// cChallengeObjective's ObjectiveTriggers (attrib D4965ED3BD43EC44, 14 bools: bit n is the n-th). An Active objective's scripts run
// only when one of its own events happens (EvaluateCompletionObjetive 0x82C6E4B0; research/OBJECTIVE_ENGINE.md). Not listed: those
// no story objective asks for (ChallengeComplete, BrakedOrPushed, SkaterStateChange, ManualPumped, GrindComplete).
namespace objective_trigger {
inline constexpr std::uint32_t wiped_out=1u<<0,sequence_complete=1u<<1,trigger_enter=1u<<2,group_objective_complete=1u<<4,session_marker_set=1u<<5,
    air_complete=1u<<9,continuous_standard=1u<<12,continuous_wipeout=1u<<13;
}
// A hint callback (class challenge_failure_objective, listed by the objective's attrib ECAEB8E619A68AF3, which the
// cChallengeObjective ctor 0x82C726E8 puts in its hint list): cChallengeObjective::ExecuteHintObjectives 0x82C755B8 runs them in
// order with the objective's own `vars` (PersistentDataSerializer::PushVars by objective key) and the first that returns true
// starts its presentation events (callout / speech). RECOVERED: a hint never fails the objective.
struct HintObjective { std::string name, source; std::vector<PresentationEvent> events; };
struct Objective { std::string id, name, label_hint, source, source_record; bool checkbox_row{true}; std::optional<std::uint32_t> trigger_activation_mode;
    int fraction_total{};                             // the authored Int16: the N of an "n/N" row
    std::optional<bool> display_in_hud;             // S3MIS020: challenge_objective DisplayInHUD when authored
    bool hints_first{};                               // S3MIS020: attrib B053106604767956 (DoFullCompletionTest 0x82C752A8 order)
    std::vector<PresentationEvent> activation_events; // S3MIS020: ActivationEvents (E73C9CF0F75A6FCD), started when the objective activates
    std::vector<HintObjective> hints;                // S3MIS020: hint callbacks (ECAEB8E619A68AF3)
    // S3MIS020: FailureObjectives (40D40861DD9A6CC6): inline handlers; `text` = the failure HAL id (slot 12), often empty.
    // ==== career story ==== `own_events`: a challenge_failure_objective record (B69AF085F7A6D275) with presentation events of its own.
    struct Failure { std::string name, source, text; bool own_events{}; std::vector<PresentationEvent> events; };
    std::vector<Failure> failures;
    // ==== career story ==== run-time catalogue only, not serialized
    std::optional<std::uint32_t> triggers;                          // objective_trigger bits; absent (a probe, an old bundle): see ObjectiveRuntime
    std::string points_valid;                                       // the PointsValid script (41CBF3F0889DE6B3): do these points count for the group
    bool master{};                                                  // completing it completes the whole group
    std::string highlight_scene;                                    // the scene its replay plays (HighlightDefinition 928F9D693922D585 +16)
    std::vector<PresentationEvent> completion_events,failure_events;
    std::string label_args; };                                      // the numbers of its text ("800" for "Get {0:points} pts over the Gap"), between commas
// The group a Challenge Map row stands in (its map_category record, 82644228): its place among the groups and the text id of its heading.
struct MapCategory { int order{}; std::string heading; };
// A fe_map_icons record: its picture (a texture of minimap.rx2) and how far off the round minimap still shows it, in metres.
struct MapIcon { std::string picture; float range{}; };
struct Mission {
    std::string id, title, description, family, district;
    std::optional<float> follow_max_distance_meters;
    // challenge_local_data fields retained from the user's retail db.big export.
    // Values are optional because different challenge families do not author every FTL field.
    std::optional<float> countdown_delay_seconds, team_introduction_delay_seconds;
    std::optional<float> out_of_bounds_seconds, replay_wait_seconds;
    bool spawn_offboard{}, reset_ai_lines_on_bail{}, reset_ai_lines_on_session_marker{};
    bool reset_objectives_on_session_marker{},reset_objectives_on_wipeout{}; // A2A0A85FD02759BF, 59F6A63F5900A8C9: the running objectives forget their data
    std::string unique_trick_group; // ==== career story ==== 70DB0D8920D16EFE: the trick group whose different tricks a film counts
    std::string central_complete, central_failed, central_return_to_area, central_team_indication;
    std::string audio_player_restart, audio_player_failed, audio_player_quit, audio_player_succeed, audio_player_won;
    std::uint32_t challenge_type=0xffffffffu;
    bool lists_objectives=true; // challenge_global_data 4C807B9C7F6C6F47: "Challenge Objectives" is in the pause menu while it runs (8261F790)
    bool called_out=false;      // C1FC992A38DB8136: the camera man calls the player over at its sign-up (8255C310); both run-time catalogue only
    // What is said when its poster stands (C1DAC73C643641E5), on accepting (A395EE23289D5D92) and on declining (7FDD51505C384C8E); character 104
    // or id 0: nothing. Run-time catalogue only.
    struct SpokenLine { int character=104,id=0; };
    SpokenLine poster_line,accept_line,decline_line;
    // Signing up takes the player to its start (cChallengeTeleportManager::OnChallengeSelect 82D55BF0): not to an Own the Spot (9), for an
    // anywhere photo or film (35, 37, 39) or for a lot (52).
    bool takes_to_start()const{return challenge_type!=9&&challenge_type!=35&&challenge_type!=37&&challenge_type!=39&&challenge_type!=52;}
    // What the sign-up poster and the map's details list (8264C9C8, 8264D130; run-time catalogue only): the goals shown in the HUD when the
    // record says so (858D73CD6085C8EC); a race and an Own the Spot have one line of their own for owning it and one for killing it.
    bool poster_goals=true;
    std::string own_line,kill_line;
    std::vector<std::string> map_tags;
    MapCategory map_category; bool team_challenge{}, debug_only{}; // (run-time catalogue only)
    std::string map_icon; // its ChallengeIcon (E616ACDF5A36BFAC): the name of an icon record; run-time catalogue only
    bool skaters_on_map{}; int map_marks{}; // the round minimap: its AI skaters are dots; how many of its marks show, the nearest (0: all)
    int teammate{}; // the teammate (1..4) a team photo or film is of: skated as them, named in its texts; 0: the player (run-time catalogue only)
    // Where its end puts the player, on foot (EndTeleport, 82D553B0; run-time catalogue only): a locator of that world (a world collection's name);
    // `when_given_up`: also when it was left or lost, and with `fresh_world` that world is then loaded anew.
    struct EndPlace { std::string world,locator; bool when_given_up{},fresh_world{}; };
    std::optional<EndPlace> end_place;
    bool fresh_world_on_restart{}; // 14B9CB1A659C5417, 82D55548: a restart or a retry loads the world anew, its park is as the game has it
    // ==== career story ==== the park editor while it runs (825C79E0, 825CB440): the place where leaving it puts the player (empty: the
    // park's start), and whether its cursor takes props as well.
    std::string editor_exit;
    bool editor_takes_props{};
    bool object_dropper{}; // the LB quick menu's object dropper opens while it runs (EnableObjectDropper, 82668EB8)
    // The goal card (GetDisplayedObjectives 82C6D5E8), in ObjectiveStatus bits: the goals that stay on it, those that are news for a second when
    // they have just changed to it, and whether the live goals stay beside such news.
    std::uint32_t card_states=~0u,card_news=~0u;
    bool card_live_beside_news=true;
    struct SpotRequirements { float own{},kill{}; };
    std::optional<SpotRequirements> spot;
    float signup_half_extent{}; // Original global field8022BA64CB8E431D (native bbox generation).
    std::optional<std::array<float,16>> start;
    std::optional<std::array<float,16>> arrival; // ==== career story ==== where a player sent to `start` stands (its position slot 0; run-time catalogue only)
    std::string signup_district; // where `start` is when that is not the challenge's own world (the Stadium contest: in University), else empty
    const std::string& start_district() const { return signup_district.empty() ? district : signup_district; }
    std::optional<std::array<float,16>> challenge_start;
    // S3MIS015: second authored mission-start spawn slot (FTL AI leader).
    std::optional<std::array<float,16>> leader_start;
    // ==== career story ==== every position slot of the challenge's start locator (run-time catalogue only, not serialized):
    // slot n is where AI.RepositionAI / SpawnAIAtLocation puts skater n (0 the player; a race's opponents 1..).
    std::vector<std::array<float,16>> start_slots;
    struct EndpointIndicator {
        std::uint64_t spline_guid;
        std::array<float,16> transform;
        std::uint64_t ribbon_indicator{}, ribbon_colour{}; // (as a SplineIndicator's)
    };
    std::optional<EndpointIndicator> endpoint_indicator;
    // S3MIS016: every objective's spline VisualIndicators (ribbon_indicator / ribbon_spline, e.g. the glowing grind
    // spline of film_univ_05). `objective` indexes `objectives`.
    struct SplineIndicator { std::uint32_t objective{}; std::uint32_t source{}; /* 0: visual_indicators_sk82 shape at a locator; 1: world-space spline in the challenge arena (grind highlight) */ std::uint64_t spline_guid{}; std::array<float,16> transform{};
        std::vector<std::array<std::array<float,4>,4>> segments; /* source 1: the arena cubic (a,b,c,d), world space */
        std::uint64_t ribbon_indicator{}, ribbon_colour{}; /* ==== career story ==== source 0: the ribbon_indicator (style and shape) and ribbon_spline_colour keys */ };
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
    // ==== career story ==== what the challenge does to the props of the world while it runs (DmoResetOperations, 8255EBE0; run-time
    // catalogue only, research/MISSION_DMOS.md): 0 Reset = the props in the volume go back to their authored places, 1 Clear and
    // 2 Save = they are gone until the challenge ends.
    struct PropOperation { std::uint32_t type{}; Volume volume; };
    std::vector<PropOperation> prop_operations;
    bool redo_props_on_restart{}; // the operations run again on a restart and a retry
    bool static_props{};          // its own props stand fixed: no hit moves them, no hand takes them
    // A world script of its groups (0x00EB0029; run-time catalogue only): presentation events 58 / 59 start one of its state graphs.
    struct WorldScript {
        std::uint64_t id{};                                                   // the GUID its events and WorldScripting.GetSharedVars name
        std::map<std::uint32_t, std::uint64_t> commands;                      // FNV-1 32 of the command: the state graph's key
        std::vector<std::pair<std::uint64_t, std::array<float,16>>> splines;  // self.Model.Spline: a spline's id and the place where it starts
    };
    std::vector<WorldScript> world_scripts;
    // The cutscenes with characters it can start, by scene name (run-time catalogue only): the ones of its introduction (a pro's own
    // challenge) and the celebration of its win. The district loads their characters.
    std::vector<std::string> scenes;
    std::vector<std::string> signup_scenes; // the cutscenes of its first sign-up (96A46E5F831631C6), shown once in a career; run-time catalogue only
    // ==== contests ==== a contest with people in its stands (run-time catalogue only): the livingworld_categorygroups record they come from; 0 none.
    std::uint64_t crowd_people{};
    std::uint64_t photo_effects{}; // the photo_effects record a photo is printed with (run-time catalogue only): not always the one with its own name
    std::uint32_t flow_type{0}, flow_count{1};
    // ==== career story ==== Own the Lot (run-time catalogue only, not serialized): a lot's OnlineFreeSkateActivities (the keys of
    // its activities' `challenges` records, the hash of their ids, in the lot's order) and an activity's parent lot (global
    // field 9233A3E52805D3FC) and kind (85D6B2C6AE61DD8B: 0 accumulation, 1 gaps, 2 tag, 3 solo shot, 4 survival, 5 trick list).
    std::vector<std::uint64_t> lot_activity_keys;
    std::uint64_t lot_parent_key{};
    std::uint32_t lot_activity_kind{};
    // owned_objectives is the list the retail graph groups itself (Objectives / ObjectivesSolo: Own the Lot activities, 1-Ups, demos, races, dominations),
    // not an ObjectivesOwned group: only the retail graph can run such a challenge.
    bool graph_group{};
    // ==== career story ==== an Own the Spot's OTSTriggerBoundary (C2A054ABF59E414C): the trigger volume whose first visit
    // discovers the spot (TU3 cChallengeOtsDiscoveryManager 0x8255BD38). Run-time catalogue only, not serialized.
    std::optional<std::uint64_t> spot_trigger_volume_id;
};
// ==== career story ==== a named place of the game world: one of a district's global locators (`scope` = its stream directory) or
// of a missions.big group's own (`scope` = the group), lower case. Its position slots are where skater n of a request stands.
struct Locator { std::string scope; bool global{}; std::array<float,16> matrix{}; std::vector<std::array<float,16>> slots; };
// One list of the Challenge Map. `headed`: headings even over a single group, on the Active and on the Completed tab. Without a `source` it is
// the empty line under the team challenges.
struct MapFilter { std::string id,label,helper,source; std::array<bool,2> headed{}; };
struct MapLocation {
    std::string id,title,description,locator; std::array<float,16> transform{}; MapCategory category;
    std::uint32_t unlock_category{},unlock{}; // the unlockable that puts it on the map; 0: there from the start
};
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
    std::string sort_order; // the letters in the order the map's rows are sorted by (ID_COMMON_SORTING_FORMAT); empty in a packed bundle
    std::map<std::string, MapIcon> map_icons; // by name; run-time catalogue only
    std::string location_category_title;
    std::vector<MapDistrict> map_districts; // v8: Locations tab districts in the retail listing order
    std::vector<ProgressionOperation> career_start;
    std::vector<CompletionAction> completion_actions;
    // ==== career story ==== every locator by name (run-time catalogue only), for the places a challenge's graph names
    void add_locator(std::string_view name,Locator);
    // The challenge's own (its hulls' groups), else its district's, else another group's: TU3 asks the arenas that are loaded, and
    // the names are unique but for a few hall of meat markers. `loaded`: not another group's. nullptr: no such place.
    const Locator* locator(const Mission&,std::string_view name,bool loaded=false) const;
    // Where position `slot` of a locator is (RECOVERED cLocationManager::GetSpawnLocation 82910EB0).
    std::optional<std::array<float,16>> place(const Mission&,std::string_view name,int slot=0) const;
private:
    std::unordered_map<std::string,std::vector<Locator>> locators_;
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
// A native's value; the map is a Lua table of numbers (Terrain.GetTintColour {r,g,b,a}, WorldScripting.GetSharedVars: "pedHandles.3" is
// the third item of its inner table).
using NativeValue = std::variant<std::monostate, bool, double, std::string, std::map<std::string, double>>;
struct Frame {
    Point position{};
    std::optional<Body> body; // none: standing at `position`
    std::optional<bool> in_sequence, sequence_completed, went_off_board, wiping_out, used_session_marker;
    // ==== career story ==== this tick's events (the simulation's messages, 82DF18B0); what an objective remembers of them is its own.
    struct Trick { std::string name; std::set<std::string> groups; };
    std::vector<Trick> tricks;       // finished tricks, no taps (cMsgTrickComplete)
    float sequence_score{};          // the landed sequence's score, on the tick it completed
    float points_awarded{};          // how much the score grew this tick (cMsgPointsAwarded)
    bool bailing{};                  // the bail is being scored: until its respawn is asked for or counts down (0x82DAE4F0)
    float bail_score{};              // the bail's score, while it runs and on the tick it is over
    struct Air { float height{},spin_degrees{}; int body_flips{}; std::set<std::pair<int,int>> achievements; }; // {entity type, eContextualAchievementType}
    std::optional<Air> air;          // a landed air (cMsgAirCompleted)
    struct Grind { float length{}; std::vector<std::uint64_t> splines; };
    std::optional<Grind> grind;      // a finished grind (cMsgGrindCompleted)
    int pushes{};
    std::optional<float> pump;       // a pump's acceleration, 0 when it ends (cMsgManualPumped / cMsgManualPumpEnded)
    // Leader.GetDistanceToSkater / GetDistanceToNearestAISkater (follow-the-leader): need a leader AI skater.
    std::optional<float> distance_to_leader, distance_to_nearest_ai_skater;
    // Further natives by "Module.Function" (S2 objective_natives.rs names): a present entry is the native's
    // value; an absent one stays missing telemetry. `values` answer no-argument natives (booleans as 0/1, listed
    // in `booleans`); `memberships` answer one-string-argument natives such as Tricks.BeganTrick(name).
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
    std::optional<bool> value; // absent: not evaluated this tick, or (with `error`) the port lacks something the script asked for
    std::string error;         // with a value: the script itself failed and its ValueOnError counts (ExecuteScript 0x82C75EC8)
    bool hint{}; // a hint callback's result (`objective` is the hint's name)
};
// cChallengeObjective status (eObjectiveStatus, RECOVERED values; HUD mapping in MISSION_SYSTEM_AUDIT 2026-11-10).
enum class ObjectiveStatus : std::uint32_t { disabled = 1, enabled = 2, active = 4, complete = 8, failed = 16 };
// What a group reports: the messages it posts and the presentations its objectives start, in order.
struct RuntimeEvent {
    enum class Kind { presentation, complete, all_complete, failed, not_enough_points, points_added } kind{};
    int index{-1};                        // the objective's place in its group (the points objective is the last)
    std::string objective, source;        // presentation: whose events ("activate", "complete", "failed", or the hint's / failure's name)
    std::vector<PresentationEvent> events; // presentation: one whole presentation group
    int failed_index{};                   // failed: which failure of the objective (its place in its own list)
};
PredicateResult evaluate_map_filter(const Mission&,const MapFilter&);
// The challenge's objective groups on the game's events, as TU3 runs them (research/OBJECTIVE_ENGINE.md): the Owned group and the Kill It
// groups. An objective without trigger data (a probe, an old bundle) runs every tick and on a landed sequence, one that lives for
// a sequence (mode 5) on the landed sequence only.
class ObjectiveRuntime {
public:
    explicit ObjectiveRuntime(const Mission&);
    ~ObjectiveRuntime();
    ObjectiveRuntime(ObjectiveRuntime&&) noexcept;
    ObjectiveRuntime& operator=(ObjectiveRuntime&&) noexcept;
    ObjectiveRuntime(const ObjectiveRuntime&)=delete;
    ObjectiveRuntime& operator=(const ObjectiveRuntime&)=delete;
    // One tick. A frame without in_sequence has no telemetry: nothing is evaluated.
    std::vector<PredicateResult> update(const Frame&);
    void reset();
    const Mission& mission() const;
    // Leader.AddFollowIndicator(n) / RemoveFollowIndicator(n) requests made by the objective scripts (host side
    // effect: the follow trail toward the leader). Empty when no indicator is requested.
    std::optional<int> follow_indicator() const;
    // The Owned group's (or the first Kill It group's) objective by its index in Mission::objectives.
    ObjectiveStatus status(std::size_t objective, bool killed_it = false) const;
    bool group_complete() const;
    bool killed_it_complete() const;
    // The Owned group's events since the last call (the host's own flow; a Kill It group's failure does not fail the challenge).
    std::vector<RuntimeEvent> take_events();
    // Side-effect requests the scripts made to the host (ObjectDropper.SetCatalogFilter, Terrain.Lock ...), by "Module.Function"
    // with their arguments, drained by the host.
    std::vector<std::pair<std::string, std::vector<NativeValue>>> take_requests();
    // HOST test hook (TU3's debug Lua binding Objectives.ForceObjectiveComplete 0x82C61838 / cChallengeObjectiveGroup::ForceComplete
    // 0x82C6F8C0): completes the first live objective of the group, then re-runs the flow. False when none is left.
    bool force_next(bool killed_it = false);
    // ==== career story ==== group-level access for the retail challenge state graphs (challenge::Managers): group 0 is the
    // Owned group, 1.. are the Kill It groups in the mission's order (a group without objectives is skipped). `index` is the
    // objective's place in the group, as the graphs count it; the points objective of a group with a point requirement is the last.
    std::size_t group_count() const;
    const std::vector<std::uint32_t>& group_objectives(std::size_t group) const; // the group's Mission::objectives, authored order
    std::size_t group_size(std::size_t group) const;                             // with the points objective
    ObjectiveStatus group_status(std::size_t group, std::size_t index) const;
    int group_completed(std::size_t group, bool with_points, bool with_fractions) const; // GetNumCompletedObjectives 0x82C6F5A8
    int group_fraction(std::size_t group, std::size_t index) const;                      // the n of an "n/N" row (SetFractionValue)
    // cChallengeObjective::SetObjectiveStatus as the natives use it (ForceComplete, FailAllObjectiveStatus): the status is set; a
    // completion is reported and runs the group's flow again.
    void set_group_status(std::size_t group, std::size_t index, ObjectiveStatus status);
    // The graph makes its groups itself: none is evaluated until it does.
    void close_groups();
    void make_group(std::size_t group, bool hints, bool guides = true); // Objectives.MakeObjectives / MakeObjectivesFromGroup: a fresh group
    bool guides_up(std::size_t objective) const;             // its VisualIndicators: it is Enabled or Active in a group made with them (0x82C73FC8)
    void start_group(std::size_t group);                     // Objectives.ActivateChallengeStartObjectives 0x82C61158
    void reset_group(std::size_t group, bool cumulative = true); // cChallengeObjectiveGroup::ResetObjectives 0x82C6F430
    void reset_objective(std::size_t group, std::size_t index, bool cumulative = true, bool status = true); // ResetObjective 0x82C6F4D0
    void set_group_evaluation(std::size_t group, bool on);   // Objectives.SetEvaluationStatus: off = the group sees no event
    bool group_evaluation(std::size_t group) const;
    double group_points(std::size_t group) const;            // Objectives.GetAccumulatedPoints: the points its objectives counted
    void add_group_points(std::size_t group, double points); // test hook: a banked score
    void set_group_point_requirement(std::size_t group, std::uint32_t points); // Objectives.ChangeObjectivePointsRequirement
    bool set_group_text(std::size_t group, std::size_t index, std::string text); // Objectives.ChangeObjectiveText 0x82C61010
    std::string group_text(std::size_t group, std::size_t index) const;          // the text id its row shows: that one, or the record's
    // The goal card: the places in the group of the goals it shows, `most` at the most (GetDisplayedObjectives 0x82C6D5E8), and how often its
    // rows were set up anew (+538: by a reset, and a second after a goal has changed)
    std::vector<std::size_t> shown_goals(std::size_t group, std::size_t most) const;
    unsigned card_set_ups(std::size_t group) const;
    std::string failure_text(std::size_t group, std::size_t index, std::size_t failed_index) const; // Objectives.GetObjectiveFailureHALText
    std::size_t add_unique_trick(std::size_t group);         // Objectives.AddLastUniqueTrickToList 0x82C61900: the tricks counted so far
    std::vector<std::string> unique_tricks(std::size_t group) const; // ... their names, first to last
    std::vector<RuntimeEvent> take_group_events(std::size_t group);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace skate3::missions
