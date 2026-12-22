#pragma once
#include "skate3/missions/entry.hpp"
#include "skate3/missions/bail_output.hpp"
#include "skate3/missions/world_script.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/mission_entry.hpp"
#include "skate3/assets/challenge_map.hpp"
#include "skate3/assets/hud_central.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/viewer/debug_viewer.hpp"
#include "world_directory.hpp"
#include <windows.h>
#include <Xinput.h>
#include <iostream>
#include <limits>
#include <memory>
#include <functional>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <utility>
#include <fstream>
#include <map>
#include <optional>
#include <deque>
#include <set>
#include <sstream>
#include <iomanip>
#include <cmath>
namespace skate3::viewer::host {
// Gameplay facts for the objective natives, produced by the scoring module (deck viewer score_feed.hpp).
struct GameplayTelemetry {
    std::uint64_t tick = 0;      // producer tick; a tick is consumed once
    bool in_sequence = false, sequence_completed = false, wiping_out = false, went_off_board = false;
    std::set<std::string> begun_tricks, begun_trick_groups;
    std::optional<bool> wipeout_over;
    missions::BailOutput bail;         // ==== Hall of Meat ==== the running bail (read only while wiping_out)
    bool gesturing=false;              // PhysOut scoring +188 != 37 (Gesture.IsGesturing 82C69260)
    std::vector<std::set<std::string>> completed_trick_groups; // groups of each trick completed this tick
    std::vector<std::string> completed_tricks;                 // their scoring_trick collection names
    bool off_board = false, on_ground = false, in_air = false, riding_fakie = false, grinding = false, manualing = false, nose_manual = false;
    float manual_length = 0, manual_time = 0, grind_length = 0, current_spin_degrees = 0;
    std::optional<float> grind_finished_length, sequence_points;
    bool sequence_ended = false, sequence_wiped = false, sequence_marker = false; int sequence_tricks = 0; std::array<std::int8_t,14> sequence_types{}; float sequence_grind = 0; // the ended sequence (score_feed.hpp)
    bool air_finished = false; float air_spin_degrees = 0, air_height = 0; int air_body_flips = 0;
    float air_distance = 0; bool air_wiped = false; // ==== contests ==== the finished air: metres across (Scoring2 +9804), its reward lost to a bail
};
// ==== career chain ==== what the park / DMO natives read, refreshed by the viewer every tick (HOST adapters over the port's own
// park editor, live props and grind owner; the native calls themselves are the retail scripts').
struct MissionWorldView {
    struct Prop { std::string name; std::array<float,3> at{}, lo{}, hi{}; std::uint64_t guid{}; }; // the challenge's placed props (world AABB; guid: the script's name for it)
    struct Piece { std::uint32_t handle{}; std::uint64_t recipe{}; std::array<float,3> at{};
        // ==== career story ==== the piece's axes (rows 0..2, scaled as placed) and its model's local bounds (Terrain.IsInVolume
        // tests that box, isinvolume-report.md); `bounded` false: only `at` is known
        std::array<std::array<float,3>,3> axes{{{1.f,0.f,0.f},{0.f,1.f,0.f},{0.f,0.f,1.f}}}; std::array<float,3> lo{}, hi{}; bool bounded=false; };
    std::vector<Prop> props;
    std::vector<Prop> park_objects;                   // the park's DMOs (park_session::park.objects), in list order
    int quick_menu_sub{-1};                           // the editor's quick menu submenu while open (0 main, 2 colour, 3 branding, 4 style)
    bool grabbing{};                                  // off-board grab / push of a prop (PhysState_OffBoard_Pushing 502)
    std::array<float,3> player{};
    std::optional<std::array<std::uint64_t,2>> grind_guids; // the grind's spline GUIDs while grinding (GrindOutputFields +224 / +232)
    bool in_dropper{}; int fe_mode{};                 // object dropper open; its FE mode (1 free cam, 2 catalog, 3 manipulate, 4 group select)
    std::vector<Piece> held, highlighted, pieces;     // held / highlighted items and the park's placed pieces
};
class MissionHost {
    missions::Catalog catalog_;
    missions::CareerProgression career_;
    bool content_browser_{};
    std::string active_district_;
    missions::EntryController entries_;
    const missions::Mission* initial_{};
    std::unique_ptr<missions::ObjectiveRuntime> runtime_;
    std::uint64_t last_tick_=(std::numeric_limits<std::uint64_t>::max)();
    std::vector<missions::PredicateResult> results_;
    std::string error_,last_log_;
    WORD previous_buttons_{};
    std::string requested_id_;
    bool wiping_=false;float out_of_range_seconds_=0.f;
    bool sequence_active_=false;
    bool feed_in_air_=false;std::optional<missions::Point> feed_air_start_;
    std::set<std::string> sequence_trick_groups_, sequence_tricks_;
    bool kill_it_replay_{};
    // cChallengeObjective::mCompletedTricks: the last 32 tricks completed while the objective is active (S2
    // objectives.rs TrickCompleteMsg; INFERRED for Skate 3), held here as their trick-group sets.
    std::deque<std::set<std::string>> completed_groups_;
    std::set<std::string> latched_;   // owned objectives whose predicate has returned true
    // cChallengeObjective accumulators (S2 objectives.rs; reset with the objective): trick history, grind lengths,
    // sequence points, the last finished air. INFERRED for Skate 3.
    std::deque<std::string> completed_names_;
    struct Accumulators { float last_grind=0,max_grind_seq=0,total_grind_seq=0,total_grind=0,last_sequence_points=0,accumulated_points=0;
                          float air_spin=0,air_height=0; int air_flips=0; } acc_{};
    std::uint64_t telemetry_tick_=(std::numeric_limits<std::uint64_t>::max)();
    std::string completed_title_;
    bool last_completed_killed_it_{};
    std::optional<std::uint64_t> owned_pending_tick_;
    // ==== career chain ==== the running challenge's presentation output: the tutorial callout (hud2/hudtutorial, event 20 / 21), the last
    // speech line (event 3: speaker + line id; speech playback is not ported), and the scripts' host requests.
    std::optional<std::string> callout_;
    std::vector<std::string> callout_buttons_; // events 56 (clear) / 57 (add a park-editor action) -> button names
    // A started presentation group plays its events in order; Wait (4, arg1 = seconds) holds the rest of that group
    // (cChallengePresentationDirector::StartPresentation 0x82DBACA0 runs a group's event list; RECOVERED event names, timing INFERRED).
    struct PresentationGroup { std::string objective, source; std::vector<missions::PresentationEvent> events; std::size_t next{}; float wait{}; };
    std::vector<PresentationGroup> presentations_;
    std::string last_speech_;
    // ==== career story ==== presentation events of type 3 (a character's name + a mission speech id): taken by the game's speech
    std::vector<std::pair<std::string,int>> presentation_speech_;std::set<std::string> speech_logged_;
public:
    std::vector<std::pair<std::string,int>> take_presentation_speech(){return std::exchange(presentation_speech_,{});}
private:
    std::vector<std::pair<std::string,std::vector<missions::NativeValue>>> requests_;
    std::function<std::optional<missions::NativeValue>(std::string_view,const std::vector<missions::NativeValue>&)> native_host_;
    std::map<std::uint64_t,std::unique_ptr<missions::WorldScript>> world_scripts_;
    std::vector<int> spawned_people_;
    bool marker_set_{};
    bool objectives_view_{};
    bool evaluation_=true;
    MissionWorldView view_;
    std::vector<std::size_t> testers_; std::vector<std::string> tester_guids_; // DMOs.AddDMOVolumeTester handles -> prop index
    static constexpr std::size_t park_tester_base=1u<<20;                          // tester targets at and above: the park's DMOs
    std::string completed_central_message_, completed_audio_hook_;
    std::string failed_audio_hook_;
    bool freeplay_{};
    const WorldDirectory* worlds_{}; // ==== worlds ==== every world's map (set by the host; null keeps the University / city-maps lookup)
    // ==== worlds ==== walk-in travel: the `teleports` challenge (ChallengeType 45, Lua stategraph `teleport`) whose TeleporterTrigger
    // volume the skater is in shows the sign-up HUD; D-pad Up posts cMsgTeleporterSignUp (SignUpHUD::UpdateDPadUp 826660F0) and the
    // Lua's yes/no popup then calls Teleport.ToWorldFileLocation(TeleportExitLocation). The viewer asks the question and travels.
    const missions::Mission* teleport_nearby_{};
    std::string teleport_request_;
    std::optional<std::array<float,16>> teleport_matrix_; // the last map destination's locator (a location, a challenge start)
public:
    // ==== skate.Park ==== the park's teleporters (block E slots, 8286D6E8): a `teleports` interaction per slot, labelled
    // ID_COMMON_TELEPORT, whose entry volume skpk_teleporter_entry_vol_%u is a 2 x 2 x 2 half-extent box at the start matrix and
    // whose exit is the end matrix (remaining.md 7.3; the HUD wording INFERRED from the shared `teleports` machinery).
    struct ParkTeleport{std::array<float,16> start{},end{};};
    void set_park_teleports(std::vector<ParkTeleport> t){park_teleports_=std::move(t);park_teleport_nearby_.reset();}
    bool take_park_teleport(){return std::exchange(park_teleport_taken_,false);}
private:
    std::vector<ParkTeleport> park_teleports_;std::optional<std::size_t> park_teleport_nearby_;bool park_teleport_taken_=false;
    // A map location: an fe_locations row ("fe:") or a skate.Park world row ("park:<world>").
    static bool location_id(std::string_view id){return id.starts_with("fe:")||id.starts_with("park:");}
    // The world (WorldStream) a Locations row goes to: its district's, or for a skate.Park row the park world's stream.
    std::string location_world(const missions::MapDistrict& d,const missions::MapLocation& l)const{
        if(!d.world.empty())return d.world;
        if(l.id.starts_with("park:")&&worlds_)if(const auto* w=worlds_->find(l.id.substr(5)))return w->stream;
        return {};
    }
public:
    // Heading of a locator in the --spawn-yaw convention, atan2(Z.x, Z.z): Actor::Teleport takes the locator matrix as is
    // (maps-tu3-travel.md); TeleportPlayerNow 82DB8998 takes row 2 (Z) with Y zeroed as the deck's forward (RECOVERED).
    static float locator_yaw(const std::array<float,16>& m){return std::atan2(m[8],m[10])*57.29578f;}
private:
    // The challenge map's world -> map transform (sub_8268DB68): world tMapInfo {A, B, C, D, E, F} (field 20BBC594CD2FAEF8)
    // and Vector2 (B88A4034D63E905E), keyed by lower-case world name. ==== retail direct ==== read with the world list from db.big
    // and the DLC packs' vaults (set_worlds: WorldEntry::map_info, inherited fields resolved); the converted
    // private/mission-data/world-mapinfo.tsv only where a checkout still has it and the world list has no row.
    std::map<std::string,std::array<float,8>> map_info_;
    void read_map_info(const std::filesystem::path& file){
        skate3::io::ifstream in(file);std::string line;
        while(std::getline(in,line)){
            std::vector<std::string> f;std::size_t at=0;
            for(std::size_t tab;(tab=line.find('\t',at))!=std::string::npos;at=tab+1)f.push_back(line.substr(at,tab-at));
            f.push_back(line.substr(at));
            if(f.size()<11||f[0]=="world")continue;
            std::array<float,8> v{};
            try{for(std::size_t k=0;k<8;++k)v[k]=std::stof(f[3+k]);}catch(const std::exception&){continue;}
            map_info_[lower_ascii(f[0])]=v;
        }
    }
    static std::string lower_ascii(std::string v){for(auto& c:v)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return v;}
    // pos = (x, z) + Vector2; out = (E / (A - B) * (pos.x - centre.x) * 0.99, F / (C - D) * (pos.y - centre.y) * 0.95)
    // (0.99 @820ED5E8, 0.95 @82072818), no clamp; added to the map component clip's stage origin.
    std::optional<std::array<float,2>> map_offset(const std::string& world,float x,float z)const{
        const auto it=map_info_.find(lower_ascii(world));
        if(it==map_info_.end())return std::nullopt;
        const auto& [a,b,c,d,e,f,ox,oy]=it->second;
        const float w=a-b,h=c-d;
        if(w==0.f||h==0.f)return std::nullopt;
        return std::array<float,2>{e/w*(x+ox-(b+w*.5f))*.99f,f/h*(z+oy-(d+h*.5f))*.95f};
    }
    // A career-start operation that belongs to a DLC pack's starting graph: it activates a challenge of a DLC world (worlds.tsv package
    // column) or an action whose completion challenge is one.
    bool dlc_start_operation(const missions::ProgressionOperation& op)const{
        const auto dlc_mission=[&](std::string_view id){
            const auto* m=catalog_.find(id);const auto* w=m&&worlds_?worlds_->find(m->district):nullptr;
            return w&&!w->package.empty()&&w->package!="-";};
        if(op.method=="ChallengeStatus.ActivateChallenge")return dlc_mission(op.target);
        for(const auto& a:catalog_.completion_actions)if(a.id==op.target)return dlc_mission(a.mission);
        return false;
    }
    // ==== missions ==== follow the leader (deck viewer, challenge_ai_lines.hpp): Leader.GetDistanceToSkater /
    // GetDistanceToNearestAISkater inputs and a session-marker use, held until the next objective tick consumes them.
    std::optional<float> leader_distance_,nearest_ai_distance_;
    // ==== Anywhere photos ==== the photographer the LB quick menu placed (matrix: X, Y, Z axes and position, column-major 16), the
    // player's last point and the bumpers (Input.IsLeft/RightBumperHeld).
    std::optional<std::array<float,16>> photographer_;std::uint64_t photographer_version_{};
    missions::Point last_point_{};bool left_bumper_{},right_bumper_{};
    bool marker_used_{};
    std::uint64_t accepts_{},completions_{};
    std::string last_completed_id_;
public:
    struct CareerResult { std::string id; unsigned tier; };
private:
    std::vector<CareerResult> accepted_career_results_;
    // ==== missions ==== objectives_shared volume handler h_7D651E5976F7947C (RECOVERED): when the leader enters
    // FTLEndVolume the AI is pinned, the DistanceMeter hidden and FollowTheLeaderRemainingTimer =
    // ChallengeTimer.AddHUDCountdownTimer(10.0) starts with the TimerHUD; its expiry is the challenge timer end, evaluated
    // by h_F391D911B79101B2 as eChallengeFlow.Lose -> CentralMessageHALIDChallengeFailed -> the end screen.
    std::optional<float> follow_remaining_;
    bool leader_end_volume_reached_{};
    bool endpoint_event_{}; // presentation event 66 ran (the finish indicator is shown)
    bool result_in_{};      // ==== career story ==== the graph showed its result (won / lost): the challenge's indicators are gone
    std::uint64_t failures_{}, timer_ends_{};
    std::string last_failed_id_,failed_message_;
    static std::string format_objective(std::string value,std::optional<float> distance_meters){
        constexpr std::string_view token="{0:distance.1}";
        if(distance_meters){
            std::ostringstream formatted;formatted<<std::fixed<<std::setprecision(1)<<(*distance_meters*3.f);
            const auto replacement=formatted.str()+" ft";
            for(std::size_t at=0;(at=value.find(token,at))!=std::string::npos;at+=replacement.size())value.replace(at,token.size(),replacement);
        }
        return value;
    }
public:
    // The old converted bundle (private/missions/*.s3mission, tools/mission_data/prepare_district.py). Kept for --mission-bundle;
    // the game builds its catalogue from the retail archives instead (the constructor below).
    MissionHost(const std::filesystem::path& bundle,std::string_view id,std::string district="DIST_University",bool content_browser=false,bool freeplay=false)
        :MissionHost(missions::Catalog::read(bundle),bundle.parent_path().parent_path()/"mission-data"/"world-mapinfo.tsv",id,std::move(district),content_browser,freeplay,bundle.string()){}
    // ==== career story ==== the catalogue built at run time from the retail archives (challenge::build_retail_catalog).
    MissionHost(missions::Catalog catalog,const std::filesystem::path& map_info,std::string_view id,std::string district="DIST_University",bool content_browser=false,bool freeplay=false,const std::string& source="the retail archives"):catalog_(std::move(catalog)),career_(catalog_),content_browser_(content_browser),active_district_(std::move(district)),entries_(catalog_,active_district_),freeplay_(freeplay){
        if(!content_browser_&&catalog_.career_start.empty())throw std::runtime_error("Career startup data missing; regenerate the mission bundle");
        if(catalog_.format_version<20)std::cout<<"MISSION_BUNDLE WARNING "<<source<<" is S3MIS0"<<catalog_.format_version
            <<": no objective flow, hints, failure handlers or park missions' world data (career chain). Regenerate it: "
               "python -B tools/mission_data/prepare_district.py --all-worlds (research/CAREER_CHAIN.md)"<<std::endl;
        else if(catalog_.format_version<21)std::cout<<"MISSION_BUNDLE WARNING "<<source
            <<": regenerate as S3MIS021 to load the retail Kill It objective groups (research/CAREER_CHAIN.md)"<<std::endl;
        read_map_info(map_info);
        entries_.set_admission([this](std::string_view mission){return content_browser_||career_available(mission);});
        // ==== career chain ==== a completed challenge drops its walk-in sign-up, marker and sign-up character (user request
        // 2026-11-11; HOST policy: retail keeps completed challenges replayable, here through the Challenge Map / Retry).
        entries_.set_walk_in_filter([this](std::string_view mission){return content_browser_||!career_completed(mission);});
        requested_id_=std::string(id);
        initial_=catalog_.find(id);
        if(id.empty()||location_id(id)||(!content_browser_&&!career_available(id)))for(const auto& m:catalog_.missions)if((content_browser_||career_available(m.id))&&m.start_district()==active_district_&&m.start&&!m.owned_objectives.empty()){initial_=&m;break;}
        // A map location (fe:) opens its district even when no mission there is unlocked yet: any mission of the district only serves as the placeholder definition.
        if(!initial_&&(id.empty()||location_id(id)))for(const auto& m:catalog_.missions)if(m.start_district()==active_district_&&m.start){initial_=&m;break;}
        if(!initial_&&(id.empty()||location_id(id))&&!catalog_.missions.empty())initial_=&catalog_.missions.front();
        if(!initial_)throw std::runtime_error("Mission not in bundle district: "+std::string(id));
        std::cout<<"MISSION_ENTRY district="<<active_district_<<" initial="<<initial_->id<<"; original signup HUD/poster; native progression admission and mission completion pending\n";
    }
    // ==== career story ==== the session's retail career (viewer/examples/retail_career.hpp: challenge::Progression, the game's own
    // progression graphs) in place of the packed CareerProgression: what is available / completed, completions, the auto sign-up,
    // the save snapshot and the reward totals all go to it.
    struct RetailCareer {
        std::function<bool(std::string_view)> available, completed;
        std::function<bool(std::string_view)> killed; // completed as Killed It (the stored tier)
        std::function<std::array<std::uint32_t,2>(std::string_view)> reward_preview; // board sales of the Owned / Killed blocks
        std::function<bool(std::string_view,bool)> complete; // (id, killed it) -> the career advanced
        std::function<std::optional<std::string>()> pending_auto_signup;
        std::function<void()> consume_auto_signup;
        std::function<missions::CareerProgression::Snapshot()> snapshot;
        std::function<bool(std::uint64_t,std::uint64_t,std::uint64_t)> rewards;
        // Own the Spot discovery (retail_career.hpp): allowed by the story, and per spot once the player has been in it
        std::function<bool()> discovery_allowed;
        std::function<bool(std::string_view)> discovered;
        std::function<void(std::string_view)> discover;
        std::function<void(std::string_view)> started; // a challenge begins: it is no longer "new" on the Challenge Map (TU3 0x827CD038)
        std::function<bool(std::string_view)> fresh;   // offered and never started
    };
    void set_retail_career(RetailCareer career){
        retail_career_=std::move(career);
        // the start-up challenge again, now against the real career: the requested one when it is unlocked, else the first available here
        // With the retail career every challenge type that has a sign-up in the career can start (its state graph runs it): the
        // families below, base game and DLC; not the online variants (`_ol`), the Own the Lot activities (the lot starts them), the
        // battles (Party Play / online), the free-skate locations, the teleporters and gotos (walk-through, not signed up for).
        entries_.set_startable([](const missions::Mission& m){return graph_startable(m);});
        const auto usable=[&](const missions::Mission& m){return (content_browser_||career_available(m.id))&&m.start&&graph_startable(m);};
        if(const auto* wanted=catalog_.find(requested_id_);wanted&&!runtime_&&usable(*wanted))initial_=wanted;
        else if(!runtime_&&!(initial_&&usable(*initial_)))for(const auto& m:catalog_.missions)if(m.start_district()==active_district_&&usable(m)){initial_=&m;break;}
        std::cout<<"MISSION_ENTRY career: the retail progression graphs (initial="<<(initial_?initial_->id:std::string("-"))<<")"<<std::endl;
    }
    bool retail_career()const{return retail_career_.has_value();}
    static bool graph_startable(const missions::Mission& m){
        // (no rule on the `_ol` names: race_dwtn_03_ol is a member of the career's `race` group, the last race needs it; the
        // other online variants are never made available by the career)
        std::string family=m.family;
        if(family.starts_with("dlc_"))if(const auto pack=family.find('_',4);pack!=std::string::npos)family=family.substr(pack+1); // dlc_<pack>_<family>
        for(const char* name:{"films","photos","anywhere_photos","anywhere_films","follow_the_leaders","tutorial","hall_of_meats","own_the_spots","races","street","vert","demos",
                              "1ups","dominations","own_the_lots"})if(family==name)return true; // S.K.A.T.E. records are Party Play events: no career graph ever activates one
        return false;
    }
    bool career_available(std::string_view id)const{
        if(!retail_career_)return career_.available(id);
        if(retail_career_->available(id))return true;
        // ==== career story ==== an Own the Spot is offered by discovery, not by the progression's active list
        if(!retail_career_->discovery_allowed||!retail_career_->discovered||!retail_career_->discovery_allowed())return false;
        const auto* m=catalog_.find(id);
        return m&&m->spot_trigger_volume_id&&retail_career_->discovered(id);}
    bool career_completed(std::string_view id)const{return retail_career_?retail_career_->completed(id):career_.completed(id);}
    // ==== career story ==== completed as Killed It (the stored tier; the packed career does not keep it)
    void career_started(std::string_view id){if(retail_career_&&retail_career_->started)retail_career_->started(id);}
    bool career_killed(std::string_view id)const{return retail_career_&&retail_career_->killed&&retail_career_->killed(id);}
    // The rows of a challenge's first Killed It group, as the poster / map list them.
    std::vector<std::string> killed_rows(const missions::Mission& m)const{
        std::vector<std::string> out;
        if(!m.killed_it_groups.empty())for(auto index:m.killed_it_groups.front().objectives)
            if(index<m.objectives.size()&&!m.objectives[index].label_hint.empty())out.push_back(format_objective(m.objectives[index].label_hint,m.follow_max_distance_meters));
        return out;
    }
    bool career_complete(std::string_view id,bool killed_it){return retail_career_?retail_career_->complete(id,killed_it):career_.complete(id);}
    missions::CareerProgression::Snapshot career_snapshot() const { return retail_career_?retail_career_->snapshot():career_.snapshot(); }
    // ==== career chain ==== SKATER.P RewardData totals (board sales / cash) into the career's kind 0 / 4 / 5 triggers (the board-sales
    // milestones: milestone_01_complete at 15000 opens photo_anyw_11). Fires what now holds; true when the career changed.
    bool career_rewards(std::uint64_t board_sales,std::uint64_t cash,std::uint64_t lifetime_cash){
        if(retail_career_)return retail_career_->rewards(board_sales,cash,lifetime_cash);
        career_.set_reward_totals(board_sales,cash,lifetime_cash);
        const auto before=career_.snapshot().fired;
        if(!career_.evaluate())return false;
        for(const auto& id:career_.snapshot().fired)if(!before.contains(id))std::cout<<"CAREER_ACTION fired "<<id<<" (board sales "<<board_sales<<", cash "<<cash<<")"<<std::endl;
        for(const auto& reward:career_.take_rewards())std::cout<<"CAREER_REWARD "<<reward<<" (Unlock.UnlockProgressionReward; the reward unlock is not ported)"<<std::endl;
        return true;
    }
    const std::vector<CareerResult>& accepted_career_results() const { return accepted_career_results_; }
    void clear_accepted_career_results() { accepted_career_results_.clear(); }
    // ==== worlds ==== TU3 re-activates every persistent progression action that has not fired whenever a career starts or loads
    // (827CEA60, research/SAVE_CAREER.md 3.1), so a save made before a DLC pack's starting action fired still gets that pack's challenges
    // (Danny Way's walk-in teleports among them). The port keeps no DLC starting-action ids: on a restore it re-applies the DLC part of
    // the career start (activations of DLC worlds' challenges, or of actions completed by them), skipping completed challenges and fired
    // actions. INFERRED mapping; set_worlds must come first (without the world table nothing is re-applied).
    void restore_career(const missions::CareerProgression::Snapshot& state) {
        if(retail_career_)return; // the retail career is the session's own (RetailCareer::begin loaded it once)
        auto merged=state;std::size_t challenges=0,actions=0;
        for(const auto& op:catalog_.career_start){
            if(!dlc_start_operation(op))continue;
            if(op.method=="ChallengeStatus.ActivateChallenge"&&!merged.completed.contains(op.target))challenges+=merged.available.insert(op.target).second;
            else if(op.method=="Actions.ActivateAction"&&!merged.fired.contains(op.target))actions+=merged.actions.insert(op.target).second;
        }
        if(challenges||actions)std::cout<<"CAREER_DLC_START re-applied challenges="<<challenges<<" actions="<<actions<<" (unfired DLC starting actions, TU3 827CEA60)\n";
        career_.restore(merged);
        // Actions a save left pending whose triggers already hold (e.g. photo_univ_05_complete, packed since 2026-11-12) fire now.
        if(career_.evaluate()){std::cout<<"CAREER_RESTORE fired pending actions that already hold"<<std::endl;for(const auto& reward:career_.take_rewards())std::cout<<"CAREER_REWARD "<<reward<<'\n';}
        // --mission-inspect of a challenge the restored save has unlocked: open it (it was locked before the restore).
        if(const auto* wanted=catalog_.find(requested_id_);wanted&&wanted!=initial_&&!runtime_&&career_available(wanted->id)&&wanted->start){
            initial_=wanted;std::cout<<"MISSION_ENTRY initial="<<initial_->id<<" (unlocked by the restored career)"<<std::endl;}
    }
    const std::string& active_district()const{return active_district_;}
    const missions::Mission* catalog_mission(std::string_view id)const{return catalog_.find(id);}
    // ==== career story ==== Own the Lot: the lot's activities in the lot's order (its OnlineFreeSkateActivities; without the list
    // every activity naming it), the next one the career has not completed (the first when all are), and an activity's lot.
    std::vector<const missions::Mission*> lot_activities(const missions::Mission& lot)const{
        std::vector<const missions::Mission*> out;
        const auto self=assets::attrib_hash64(lot.id);
        for(const auto key:lot.lot_activity_keys)for(const auto& m:catalog_.missions)if(m.lot_parent_key==self&&assets::attrib_hash64(m.id)==key){out.push_back(&m);break;}
        if(out.empty()&&lot.family=="own_the_lots")for(const auto& m:catalog_.missions)if(m.lot_parent_key==self)out.push_back(&m);
        return out;}
    const missions::Mission* next_lot_activity(const missions::Mission& lot)const{
        const auto all=lot_activities(lot);
        for(const auto* m:all)if(!career_completed(m->id))return m;
        return all.empty()?nullptr:all.front();}
    const missions::Mission* lot_of(std::string_view activity)const{
        const auto* m=catalog_.find(activity);if(!m||!m->lot_parent_key)return nullptr;
        for(const auto& lot:catalog_.missions)if(assets::attrib_hash64(lot.id)==m->lot_parent_key)return &lot;
        return nullptr;}
    // ==== loading times ==== the Challenge Map's location rows as "id=world" (SKATE3_TEST_TELEPORT list)
    std::vector<std::string> location_ids()const{
        std::vector<std::string> out;
        for(const auto& d:catalog_.map_districts)for(const auto& location:d.locations)out.push_back(location.id+"="+location_world(d,location));
        return out;
    }
    std::string destination_district(std::string_view id)const{
        for(const auto& location:catalog_.locations)if(location.id==id)return catalog_.district;
        for(const auto& d:catalog_.map_districts)for(const auto& location:d.locations)if(location.id==id)return location_world(d,location);
        if(const auto* m=catalog_.find(id))return m->start_district();
        throw std::runtime_error("Unknown map destination");
    }
    static bool iequals(std::string_view a,std::string_view b){return a.size()==b.size()&&std::equal(a.begin(),a.end(),b.begin(),[](char x,char y){return std::tolower(static_cast<unsigned char>(x))==std::tolower(static_cast<unsigned char>(y));});}
    void set_worlds(const WorldDirectory* worlds){
        worlds_=worlds;
        if(worlds)for(const auto& w:worlds->worlds())if(w.map_info)map_info_[lower_ascii(w.world)]=*w.map_info;
    }
    // The converted map of a world / stream: the world directory's (the installed maps, private/maps for DLC), else the old
    // private/University.skate and private/missions/city-maps packages.
    std::filesystem::path district_map(std::string_view district)const{
        if(worlds_&&!district.empty())if(auto map=worlds_->map(district);!map.empty())return map;
        if(district=="DIST_University")return "private/University.skate";
        const auto name=std::string(district.starts_with("DIST_")?district.substr(5):district);
        const auto root=std::filesystem::path("private/missions/city-maps");
        if(!skate3::io::exists(root/(name+".json")))return {};
        return root/"maps"/(name+".skate");
    }
    // The running challenge (after accept, until completion / leaving), and how many accepts there have been.
    const missions::Mission* active_mission()const{return runtime_?&runtime_->mission():nullptr;}
    // ==== challenge sign-up characters ==== a challenge whose prerequisites are met in the career (not in Free Play).
    bool challenge_available(std::string_view id)const{return !freeplay_&&(content_browser_||career_available(id));}
    // Shown in the world (sign-up marker, sign-up character, walk-in sign-up): available and not completed yet.
    bool challenge_signup_shown(std::string_view id)const{return challenge_available(id)&&(content_browser_||!career_completed(id));}
    std::uint64_t accepts()const{return accepts_;}
    // The follow countdown (seconds left) while it runs; leader_arrived() starts it once per attempt.
    std::optional<float> follow_remaining()const{return follow_remaining_;}
    bool leader_reached_end_volume()const{return leader_end_volume_reached_;}
    bool endpoint_shown()const{return endpoint_event_;} // presentation event 66 ran: the finish indicator is up
    // ==== career story ==== (user 2026-11-17: "the ending arrow doesnt dissapear after the mission is over") the finish arrow is drawn from event 66
    // or the leader's arrival until the challenge has its result (the graph's win / loss; INFERRED: retail's challenge asset group, which holds
    // the indicator, goes with the challenge's end), and never after the challenge ended.
    bool finish_arrow_shown()const{return runtime_&&!result_in_&&(leader_end_volume_reached_||endpoint_event_);}
    bool follow_active()const{return runtime_!=nullptr;}
    // An objective of the running challenge already latched complete (its spline indicator stops glowing).
    bool objective_latched(std::size_t index)const{if(!runtime_)return true;const auto& o=runtime_->mission().objectives;return index>=o.size()||latched_.contains(o[index].name);} // a challenge is running (its endpoint indicator is up)
    bool leader_inside_end_volume(const missions::Point& position)const{
        const auto* mission=active_mission();if(!mission||!mission->follow_end_volume_id)return false;
        for(const auto& volume:mission->volumes)if(volume.id==*mission->follow_end_volume_id)return volume.contains(position);
        return false;
    }
    void leader_arrived(){
        if(!runtime_||!runtime_->mission().follow_max_distance_meters||follow_remaining_)return;
        if(retail_graph_){ // ==== career story ==== the graph's triggerentercollision handler starts the timer itself
            if(!leader_end_volume_reached_){leader_end_volume_reached_=true;leader_arrival_=true;std::cout<<"MISSION_FOLLOW leader in FTLEndVolume [retail state graph]"<<'\n';}
            return;}
        leader_end_volume_reached_=true;
        follow_remaining_=10.f; // AddHUDCountdownTimer(10.0) in h_7D651E5976F7947C
        std::cout<<"MISSION_FOLLOW leader in FTLEndVolume: distance meter hidden, 10 s remaining timer started"<<'\n';}
    std::uint64_t failures()const{return failures_;} // challenge failed count (the failed central message edge)
    std::uint64_t timer_ends()const{return timer_ends_;} // challenge countdown timers that reached zero (fe timer_end)
    const std::string& last_failed_id()const{return last_failed_id_;}
    const std::string& failed_message()const{return failed_message_;}
    std::uint64_t completions()const{return completions_;} // MISSION_COMPLETE count (the central message edge)
    std::string central_complete_message()const{return completed_central_message_;}
    std::string central_complete_audio_hook()const{return completed_audio_hook_;}
    std::string central_failed_audio_hook()const{return failed_audio_hook_;}
    std::optional<int> follow_indicator()const{return runtime_?runtime_->follow_indicator():std::nullopt;}
    void set_leader_telemetry(std::optional<float> leader,std::optional<float> nearest_ai){leader_distance_=leader;nearest_ai_distance_=nearest_ai;}
    // Objectives.SetEvaluationStatus: false holds the objective group (scripts not run) - a follow challenge before its countdown ends.
    void set_objective_evaluation(bool on){evaluation_=on;}
    void note_session_marker_used(){marker_used_=true;}
    // ==== Anywhere photos ==== (photo_anyw_*: Billboard / Ad photos). Retail: started from the Challenge Map where the player is; the LB
    // quick menu's B row reads ID_PHONELIST_PLACE_PHOTOGRAPHER while HUDComponents.GetPhoneListCanShowPhotographerOption is true
    // (hudphonelist.apt, RECOVERED) and places the photographer (AnywherePhotoManager, native, not traced).
    static bool anywhere(const missions::Mission& m){return m.family=="anywhere_photos"||m.family=="anywhere_films";} // no location: started in place (the Anywhere photos, the teammates' team films)
    bool photographer_option()const{return runtime_&&runtime_->mission().family=="anywhere_photos";}
    const std::optional<std::array<float,16>>& photographer()const{return photographer_;}
    std::uint64_t photographer_version()const{return photographer_version_;}
    void set_bumpers(bool left,bool right){left_bumper_=left;right_bumper_=right;}
    // ==== Hall of Meat ==== the raw pad for the Input natives 82C63310..82C63C5C: left / right trigger 0..1, left stick X / Y, right stick X / Y -1..1
    void set_pad(const std::array<float,6>& pad){pad_=pad;}
    // INFERRED placement: where the player stands, facing the player's heading (the skater then rides past in front of the lens).
    void place_photographer(const missions::Point& at,float heading){
        if(!photographer_option())return;
        const float c=std::cos(heading),s=std::sin(heading);
        photographer_=std::array<float,16>{c,0.f,-s,0.f, 0.f,1.f,0.f,0.f, s,0.f,c,0.f, at[0],at[1],at[2],1.f};++photographer_version_;
        std::cout<<"ANYWHERE_PHOTO photographer placed at "<<at[0]<<','<<at[1]<<','<<at[2]<<" heading "<<heading<<" ("<<runtime_->mission().id<<")"<<std::endl;}
    // A Challenge Map selection of an Anywhere challenge starts it where the player is (no location to travel to).
    bool start_anywhere(std::string_view id){
        const auto* m=catalog_.find(id);if(freeplay_||!m||!anywhere(*m)||(!content_browser_&&!career_available(id)))return false;
        entries_.leave();initial_=m;reset();
        runtime_=std::make_unique<missions::ObjectiveRuntime>(*m);career_started(m->id);
        kill_it_replay_=career_completed(m->id)&&!m->killed_it_groups.empty();
        photographer_.reset();++photographer_version_;
        ++accepts_;completed_title_.clear();follow_remaining_.reset();leader_end_volume_reached_=false;endpoint_event_=false;result_in_=false;
        last_tick_=(std::numeric_limits<std::uint64_t>::max)();
        std::cout<<"MISSION_ENTRY anywhere "<<m->id<<" ("<<m->title<<"): place the photographer (LB + B)"<<std::endl;return true;}
    bool is_anywhere(std::string_view id)const{const auto* m=catalog_.find(id);return m&&anywhere(*m);}
    void note_session_marker_set(){marker_set_=true;} // ==== career chain ==== ObjectiveSessionMarker.JustSetSessionMarker (cMsgSetMarker)
    // ==== career chain ==== the host's answers to the park / DMO natives (DMOs.*, ObjectDropper.*, Terrain.*, Grind.IsGrindingGUID).
    // ==== Hall of Meat ==== the people a world script spawns (the game: the living world's pedestrians). `at` is the place's transform.
    struct PeopleHost {
        std::function<int(const std::string& model,const std::array<float,16>& at)> spawn; // a handle > 0, 0 without the model
        std::function<void(int)> unspawn;
        std::function<bool(int)> knocked_down; // Pedestrian.GetState 828A9B18: KnockDown (else Idle)
        std::function<std::string()> available_model;
    };
private:
    PeopleHost people_;
public:
    void set_people(PeopleHost people){people_=std::move(people);}
    // The world script placed at `guid` in the running challenge (nullptr: none).
    const missions::Mission::WorldScriptPlacement* world_script_placement(std::uint64_t guid)const{
        if(const auto* m=active_mission())for(const auto& w:m->world_scripts)if(w.guid==guid)return &w;
        return nullptr;}
    // A WorldScriptCommand presentation event reached it: run the command's handler (the bridge reads the chunk from db.big).
    // `spline_of`: the ribbon_spline of a name (0: none).
    void run_world_script(std::uint64_t guid,const std::string& command,std::span<const std::uint8_t> chunk,const std::function<std::uint64_t(const std::string&)>& spline_of={}){
        const auto* placed=world_script_placement(guid);const auto* m=active_mission();if(!placed)return;
        auto& script=world_scripts_[guid];if(!script)script=std::make_unique<missions::WorldScript>(placed->spline_starts.size());
        missions::WorldScript::Host host;
        host.available_model=people_.available_model;
        host.spawn=[&](const std::string& model,const std::string& place)->int{
            std::string name=place;for(char& c:name)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const std::array<float,16>* at=nullptr;
            if(name.starts_with("spline:")){const auto n=static_cast<std::size_t>(std::atoi(name.c_str()+7));if(n>=1&&n<=placed->spline_starts.size()&&placed->spline_starts[n-1][15]!=0.f)at=&placed->spline_starts[n-1];}
            else if(const auto it=m->locator_slots.find(name);it!=m->locator_slots.end()&&!it->second.empty())at=&it->second.front();
            const int handle=at&&people_.spawn?people_.spawn(model,*at):0;
            if(handle>0)spawned_people_.push_back(handle);
            std::cout<<"WORLD_SCRIPT spawn "<<model<<" at "<<place<<(at?"":" (no such place)")<<": handle "<<handle<<'\n';
            return handle;};
        host.unspawn=[&](int handle){std::erase_if(person_arrows_,[&](const auto& a){return a.handle==handle;});if(std::erase(spawned_people_,handle)&&people_.unspawn)people_.unspawn(handle);};
        host.show_arrow=[&](int handle,const std::string& shape,float height){if(const auto spline=spline_of?spline_of(shape):0)person_arrows_.push_back({handle,spline,height});};
        const auto error=script->run(chunk,host);
        std::cout<<"WORLD_SCRIPT "<<placed->graph<<' '<<command<<(error.empty()?"":": "+error)<<std::endl;
    }
    // The challenge is over: its arena goes, with its scripts and their people (INFERRED: an abandoned challenge plays no outro "stop").
    struct PersonArrow{int handle{};std::uint64_t spline{};float height{};}; // 828A5A90: the shape at the person's transform, Y + height
private:
    std::vector<PersonArrow> person_arrows_;
public:
    const std::vector<PersonArrow>& person_arrows()const{return person_arrows_;}
    void clear_world_scripts(){person_arrows_.clear();for(const int handle:std::exchange(spawned_people_,{}))if(people_.unspawn)people_.unspawn(handle);world_scripts_.clear();}
    void set_native_host(std::function<std::optional<missions::NativeValue>(std::string_view,const std::vector<missions::NativeValue>&)> host){native_host_=std::move(host);}
    void set_world_view(MissionWorldView v){view_=std::move(v);}
    const MissionWorldView& world_view()const{return view_;}
    // The park / DMO natives answered from the world view (Frame::host when the viewer sets no other host). HOST adapters; the
    // GUID -> prop join, the entity typing of props and the dropper mode reads are PROVISIONAL (research/CAREER_CHAIN.md).
    // A packed trigger volume of the running challenge (script volumes included) containing `at`; nullopt when unknown / unsupported.
    std::optional<bool> volume_contains(std::uint64_t id,const std::array<float,3>& at)const{
        const auto* mission=active_mission();if(!mission)return std::nullopt;
        for(const auto& v:mission->volumes)if(v.id==id){if(!v.supported)return std::nullopt;try{return v.contains({at[0],at[1],at[2]});}catch(const std::exception&){return std::nullopt;}}
        return std::nullopt;}
    std::optional<missions::NativeValue> native(std::string_view api,const std::vector<missions::NativeValue>& args){
        using V=missions::NativeValue;
        // ==== Anywhere photos ==== (TU3 AnywherePhotoManager natives; HOST answers: the placed photographer and the pad)
        if(api=="AnywherePhoto.HasUserPlacedPhotographer")return V{photographer_.has_value()};
        if(api=="AnywherePhoto.GetDistanceToPhotographer"){
            if(!photographer_)return V{1000.0};
            const auto& m=*photographer_;const double dx=last_point_[0]-m[12],dy=last_point_[1]-m[13],dz=last_point_[2]-m[14];
            return V{std::sqrt(dx*dx+dy*dy+dz*dz)};}
        if(api.starts_with("ObjectiveHOM."))return missions::bail_native(bail_,api.substr(13),args); // ==== Hall of Meat ====
        if(api=="Gesture.IsGesturing")return V{gesturing_};
        if(api.starts_with("Input.")){const auto held=[&](float v)->V{const auto* t=args.empty()?nullptr:std::get_if<double>(&args[0]);return V{v>=(t?static_cast<float>(*t):0.f)};};
            const auto name=api.substr(6);
            if(name=="IsLeftTriggerHeld")return held(pad_[0]);
            if(name=="IsRightTriggerHeld")return held(pad_[1]);
            if(name=="IsLeftStickHeld")return held(std::hypot(pad_[2],pad_[3])); // INFERRED: how far the stick is pushed
            if(name=="IsRightStickHeld")return held(std::hypot(pad_[4],pad_[5]));
            if(name=="GetRawLeftStickXValue")return V{static_cast<double>(pad_[2])};
            if(name=="GetRawLeftStickYValue")return V{static_cast<double>(pad_[3])};
            if(name=="GetRawRightStickXValue")return V{static_cast<double>(pad_[4])};
            if(name=="GetRawRightStickYValue")return V{static_cast<double>(pad_[5])};}
        if(api=="Input.IsLeftBumperHeld")return V{left_bumper_};
        if(api=="Input.IsRightBumperHeld")return V{right_bumper_};
        const auto text=[&](std::size_t i)->std::string{if(i>=args.size())return {};if(const auto* s=std::get_if<std::string>(&args[i]))return *s;
            if(const auto* d=std::get_if<double>(&args[i])){std::ostringstream o;o<<std::setprecision(17)<<*d;return o.str();}return {};};
        const auto number=[&](std::size_t i)->double{if(i>=args.size())return 0.;if(const auto* d=std::get_if<double>(&args[i]))return *d;if(const auto* s=std::get_if<std::string>(&args[i]))try{return std::stod(*s);}catch(...){}return 0.;};
        const auto u64=[&](std::size_t i)->std::uint64_t{const auto t=text(i);try{return std::stoull(t);}catch(...){return 0;}};
        const auto* mission=active_mission();
        const auto volume_has=[&](std::uint64_t id,const std::array<float,3>& at)->std::optional<bool>{
            if(!mission)return std::nullopt;
            for(const auto& v:mission->volumes)if(v.id==id){if(!v.supported)return std::nullopt;
                static std::set<std::uint64_t> told;if(told.insert(id).second)std::cout<<"MISSION_VOLUME "<<v.name<<" ("<<id<<") centre "<<v.center[0]<<','<<v.center[1]<<','<<v.center[2]<<" half "<<v.half[0]<<','<<v.half[1]<<','<<v.half[2]<<'\n';
                return v.contains({at[0],at[1],at[2]});}
            {static std::set<std::uint64_t> missing;if(missing.insert(id).second){std::cout<<"MISSION_VOLUME "<<id<<" is not among the challenge's "<<mission->volumes.size()<<" volumes:";
                for(const auto& v:mission->volumes)std::cout<<' '<<v.name<<'='<<v.id<<(v.supported?"":"(unsupported)")<<'@'<<v.center[0]<<','<<v.center[1]<<','<<v.center[2];std::cout<<'\n';}}
            return std::nullopt;};
        const auto entity=[](const std::string& name,int type){ // Sk8::Score::EEntityType by the prop's catalogue name (PROVISIONAL)
            std::string n;for(char c:name)n+=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            switch(type){case 18:return n.find("dumpster")!=std::string::npos;case 28:return n.find("rail")!=std::string::npos;case 29:return n.find("ramp")!=std::string::npos||n.find("kicker")!=std::string::npos;
                         case 15:return n.find("bench")!=std::string::npos;case 30:return n.find("table")!=std::string::npos;default:return false;}};
        if(api=="Dmo.GetGuid")return V{"parkobj:"+text(0)}; // a world-scripting DMO handle (WorldScripting.GetSharedVars dmoHandleN) -> its token
        if(api=="DMOs.AddDMOVolumeTester"&&text(0).starts_with("parkobj:")){ // the park's n-th DMO (handle n, 1-based; PROVISIONAL)
            std::size_t n=0;try{n=std::stoul(text(0).substr(8));}catch(...){}
            if(!n)return V{-1.0};testers_.push_back(park_tester_base+n-1);return V{static_cast<double>(testers_.size()-1)};}
        if(api=="DMOs.AddDMOVolumeTester"){
            // ==== career story ==== the prop the script names: its GUID is the placement's id (+0x60 of the group's DMO table,
            // RECOVERED for tut_univ_01: the scripts' 17841700978629720032 / 11185762359900079819 are the two dumpsters' ids).
            // Before, the k-th distinct GUID took the k-th placed prop, which swapped the two dumpsters of Movin' On Up.
            if(const auto wanted=u64(0))for(std::size_t k=0;k<view_.props.size();++k)if(view_.props[k].guid==wanted){
                testers_.push_back(k);return V{static_cast<double>(testers_.size()-1)};}
            // else the k-th distinct GUID -> the challenge's k-th placed prop (PROVISIONAL join; see the doc)
            const auto guid=text(0);auto it=std::find(tester_guids_.begin(),tester_guids_.end(),guid);
            const auto prop=static_cast<std::size_t>(it==tester_guids_.end()?tester_guids_.size():it-tester_guids_.begin());
            if(it==tester_guids_.end())tester_guids_.push_back(guid);
            testers_.push_back(prop);return V{static_cast<double>(testers_.size()-1)};}
        const auto tester_prop=[&]()->const MissionWorldView::Prop*{const auto id=number(0);if(id<0||id>=static_cast<double>(testers_.size()))return nullptr;
            const auto k=testers_[static_cast<std::size_t>(id)];
            if(k>=park_tester_base){const auto j=k-park_tester_base;return j<view_.park_objects.size()?&view_.park_objects[j]:nullptr;}
            return k<view_.props.size()?&view_.props[k]:nullptr;};
        if(api=="DMOs.IsDMOTesterReady")return V{tester_prop()!=nullptr};
        if(api=="DMOs.IsDMOInVolume"){const auto* p=tester_prop();if(!p)return V{false};if(const auto in=volume_has(u64(1),p->at))return V{*in};return std::nullopt;}
        if(api=="DMOs.ReleaseDMOVolumeTester")return V{true};
        if(api=="DMOs.IsGrabbingDMO")return V{view_.grabbing};
        if(api=="DMOs.IsTemporaryDMOInVolume"){ // a held (temporary) or placed DMO by its dropper handle
            const auto handle=static_cast<std::uint32_t>(number(0));
            for(const auto& p:view_.held)if(handle&&p.handle==handle){if(const auto in=volume_contains(u64(1),p.at))return V{*in};return std::nullopt;}
            for(const auto& p:view_.park_objects)if(handle&&p.name=="#"+std::to_string(handle)){if(const auto in=volume_contains(u64(1),p.at))return V{*in};return std::nullopt;}
            return V{false};}
        if(api=="DMOs.IsOverDMO"||api=="DMOs.IsOnDMO"){
            const int type=static_cast<int>(number(0));const auto& q=view_.player;bool hit=false;
            for(const auto& p:view_.props)if(entity(p.name,type)&&q[0]>=p.lo[0]&&q[0]<=p.hi[0]&&q[2]>=p.lo[2]&&q[2]<=p.hi[2])
                hit=hit||(api=="DMOs.IsOverDMO"?q[1]>=p.hi[1]-.1f:std::fabs(q[1]-p.hi[1])<.6f);
            return V{hit};}
        if(api=="ObjectDropper.IsInDropper")return V{view_.in_dropper};
        if(api=="ObjectDropper.IsInFreeCamMode")return V{view_.in_dropper&&view_.fe_mode==1};
        if(api=="ObjectDropper.IsInCatalogMode")return V{view_.in_dropper&&view_.fe_mode==2};
        if(api=="ObjectDropper.IsInManipulateMode")return V{view_.in_dropper&&view_.fe_mode==3};
        if(api=="ObjectDropper.IsInGroupSelectMode")return V{view_.in_dropper&&view_.fe_mode==4};
        if(api=="ObjectDropper.IsInQuickMenu")return V{view_.in_dropper&&view_.quick_menu_sub>=0};
        // The quick menu's colour / branding / style submenus (Q+112 = 2..4; INFERRED from the tutorials' "test for in colour menu").
        if(api=="ObjectDropper.IsInVisualCustomization")return V{view_.in_dropper&&view_.quick_menu_sub>=2&&view_.quick_menu_sub<=4};
        const auto has_model=[&](const std::vector<MissionWorldView::Piece>& list){const auto m=u64(0);return std::any_of(list.begin(),list.end(),[&](const auto& p){return p.recipe==m;});};
        if(api=="ObjectDropper.IsHoldingItemOfModelID")return V{has_model(view_.held)};
        if(api=="ObjectDropper.IsHighlightingItemOfModelID")return V{has_model(view_.highlighted)};
        if(api=="ObjectDropper.GetNumberOfItemsSelected")return V{static_cast<double>(view_.held.size())};
        if(api=="ObjectDropper.GetNumberOfItemsHighlighted")return V{static_cast<double>(view_.highlighted.size())};
        if(api=="ObjectDropper.GetSelectedItemTerrainID"||api=="ObjectDropper.GetSelectedItemObjectID")return V{view_.held.empty()?0.:static_cast<double>(view_.held.front().handle)};
        if(api=="ObjectDropper.GetHighlightedItemTerrainID")return V{view_.highlighted.empty()?0.:static_cast<double>(view_.highlighted.front().handle)};
        if(api=="Terrain.IsInVolume"){
            const auto handle=static_cast<std::uint32_t>(number(0));const auto volume=u64(1);
            for(const auto* list:{&view_.held,&view_.pieces})for(const auto& p:*list)if(handle&&p.handle==handle){
                // ==== career story ==== TU3 (adapter 0x8255D768, RECOVERED): the piece's local AABB as an oriented box by the piece
                // matrix: in when its world centre is inside (82DD87A8) or the box overlaps the volume (82DD8498). The port used the
                // piece origin alone: DIY Skate Park's 0.47 m target sits at the ramp's base, 0.67 m under the origin (never in).
                if(p.bounded&&mission)for(const auto& v:mission->volumes)if(v.id==volume&&v.supported){
                    std::array<float,3> c{p.at};std::array<std::array<float,3>,3> unit{};std::array<float,3> half{};
                    for(int i=0;i<3;++i){const float mid=(p.lo[i]+p.hi[i])*0.5f;for(int k=0;k<3;++k)c[k]+=mid*p.axes[i][k];
                        const float len=std::sqrt(p.axes[i][0]*p.axes[i][0]+p.axes[i][1]*p.axes[i][1]+p.axes[i][2]*p.axes[i][2]);
                        for(int k=0;k<3;++k)unit[i][k]=len>0.f?p.axes[i][k]/len:(i==k?1.f:0.f);half[i]=(p.hi[i]-p.lo[i])*0.5f*len;}
                    const bool in_now=v.contains({c[0],c[1],c[2]})||v.overlaps_box({c[0],c[1],c[2]},{missions::Point{unit[0][0],unit[0][1],unit[0][2]},missions::Point{unit[1][0],unit[1][1],unit[1][2]},missions::Point{unit[2][0],unit[2][1],unit[2][2]}},{half[0],half[1],half[2]});
                    {static std::optional<bool> last;if(last!=in_now){last=in_now;std::cout<<"MISSION_VOLUME piece "<<handle<<" box centre "<<c[0]<<','<<c[1]<<','<<c[2]<<" half "<<half[0]<<','<<half[1]<<','<<half[2]<<(in_now?" in ":" not in ")<<v.name<<'\n';}}
                    return V{v.contains({c[0],c[1],c[2]})||v.overlaps_box({c[0],c[1],c[2]},{missions::Point{unit[0][0],unit[0][1],unit[0][2]},missions::Point{unit[1][0],unit[1][1],unit[1][2]},missions::Point{unit[2][0],unit[2][1],unit[2][2]}},{half[0],half[1],half[2]})};}
                if(const auto in=volume_has(volume,p.at))return V{*in};return std::nullopt;}
            {static std::uint32_t told=~0u;if(told!=handle){told=handle;std::cout<<"MISSION_VOLUME Terrain.IsInVolume: no piece "<<handle<<" held or placed ("<<view_.held.size()<<" held";
                for(const auto& h:view_.held)std::cout<<' '<<h.handle;std::cout<<")\n";}}
            return V{false};}
        if(api=="Grind.IsGrindingGUID"){const auto g=u64(0);return V{view_.grind_guids&&((*view_.grind_guids)[0]==g||(*view_.grind_guids)[1]==g)};}
        if(api=="WorldScripting.GetSharedVars"&&world_script_placement(u64(0))){ // ==== Hall of Meat ==== (the park's own go to the native host)
            const auto it=world_scripts_.find(u64(0));return V{it==world_scripts_.end()?std::map<std::string,double>{}:it->second->shared()};}
        if(api=="Pedestrian.GetState"&&people_.knocked_down)return V{people_.knocked_down(static_cast<int>(number(0)))?1.0:0.0};
        if(native_host_)return native_host_(api,args);
        return std::nullopt;
    }
    // The tutorial callout text id to show (nullopt = hidden) and the scripts' side-effect requests since the last call.
    int last_bail_score()const{return last_bail_score_;} // ==== Hall of Meat ==== ChallengeHOMManager +28 (WipeoutOverMsg 825694D8)
    const std::optional<std::string>& callout()const{return callout_;}
    const std::vector<std::string>& callout_buttons()const{return callout_buttons_;}
    // A park-editor control action (the editor's action table at 0x8302C56C: General_Back, General_QuickMenu, ...) -> the controller
    // glyph (buttons.rx2 "button_<name>") of the input the object dropper routes it from (research/park_editor/fe.md routing and the
    // port's park_editor::read_input: left stick moves, D-pad up/down elevates, L-stick click resets; INFERRED pairing).
    static std::string editor_action_button(std::string_view a){
        static const std::map<std::string,std::string,std::less<>> table{{"General_Back","B"},{"General_QuickMenu","Back"},{"General_Delete","Y"},{"General_NewObject","X"},
            {"Manipulate_Place","A"},{"Manipulate_Rotate","R_Trigger"},{"Manipulate_LockAxesLR","R_Bumper"},{"Manipulate_LockAxesUD","R_Bumper"},{"Manipulate_Reset","L3_Click"},
            {"Manipulate_PlaceAndClone","L_Bumper"},{"Catalog_Browse","R_Bumper"},{"Catalog_Select","A"},{"FreeCam_PickUp","A"},{"FreeCam_GroupSelect","A"},
            {"FreeCam_Clone","L_Trigger"},{"GroupSelect_Confirm","A"},{"GroupSelect_Add","A"},{"GroupSelect_Remove","Y"},{"GroupSelect_Clone","L_Trigger"},
            {"General_Pan","Stick_Left"},{"General_Elevate","DPad_UpDown"},{"QuickMenu_Back","B"},{"ColorMenu_Select","A"},{"ColorMenu_Apply","A"},
            {"ColorMenu_Back","B"},{"ColorMenu_ApplyAll","X"},{"General_AdvancedModifier","L_Trigger"}};
        const auto it=table.find(a);return it==table.end()?std::string{}:it->second;}
    // The action's E+536 bit (research/park_editor/fe.md 6.2, the table order at 0x8302C56C), -1 for an unknown name.
    static int editor_action_bit(std::string_view a){
        static constexpr std::string_view names[]{"General_Back","General_QuickMenu","General_Delete","General_NewObject","Manipulate_Place","Manipulate_Rotate",
            "Manipulate_LockAxesLR","Manipulate_LockAxesUD","Manipulate_Reset","Manipulate_PlaceAndClone","Catalog_Browse","Catalog_Select","FreeCam_PickUp",
            "FreeCam_GroupSelect","FreeCam_Clone","GroupSelect_Confirm","GroupSelect_Add","GroupSelect_Remove","GroupSelect_Clone","General_Pan","General_Elevate"};
        for(int i=0;i<static_cast<int>(std::size(names));++i)if(names[i]==a)return i;
        return -1;}
    // ==== career story ==== the running challenge's control of the object dropper (see play_presentation)
    void dropper_entered(){if(runtime_){dropper_filter_=~0ull;std::cout<<"MISSION_DROPPER entered in a challenge: every input filtered (E+536 = -1)\n";}} // FE state 53 OnEnter
    std::uint64_t dropper_filter()const{return runtime_?dropper_filter_:0;}
    bool dropper_in_challenge()const{return runtime_!=nullptr;}
    std::optional<bool> dropper_enabled()const{return runtime_?dropper_enabled_:std::nullopt;} // nullopt: the challenge does not gate it
    bool dropper_ui()const{return !runtime_||dropper_ui_;}
    bool dropper_cursor()const{return !runtime_||dropper_cursor_;}
    std::vector<std::pair<std::string,std::vector<missions::NativeValue>>> take_requests(){return std::exchange(requests_,{});}
    // The objective status of a running challenge's objective (by index into Mission::objectives).
    std::optional<missions::ObjectiveStatus> objective_status(std::size_t index)const{if(!runtime_)return std::nullopt;return runtime_->status(index);}
    const missions::Mission& definition()const{return runtime_?runtime_->mission():entries_.selected()?*entries_.selected():*initial_;}
    // The authored challenge start is recovered from the retail mission bundle's locator transform.
    std::optional<std::array<float,16>> active_spawn_transform()const{
        if(!runtime_)return std::nullopt;
        const auto& mission=runtime_->mission();
        // The retail StartLocation's player slot 0 (objectives_shared spawn: AI.RepositionAI(LocalPlayerID, StartLocation)),
        // exported for every challenge from missions.big. The sign-up locator is only a fallback.
        return mission.challenge_start || !mission.signup_district.empty() ? mission.challenge_start : mission.start;
    }
    std::optional<std::array<float,16>> active_leader_spawn_transform()const{
        if(!runtime_)return std::nullopt;
        return runtime_->mission().leader_start;
    }
    std::string active_description()const{return runtime_?runtime_->mission().description:std::string{};}
    assets::HudObjectiveModel objective_hud_model()const{
        assets::HudObjectiveModel model;
        const auto* mission=active_mission();if(!mission)return model;
        model.visible=true;model.activity_title=mission->title;
        model.skatepark_tutorial=mission->family=="tutorial"&&iequals(mission->district,"DIST_StartPark"); // Mission.IsInSkateParkTutorial (INFERRED)
        const auto& objective_rows=kill_it_replay_?mission->killed_it_groups.front().objectives:mission->owned_objectives;
        std::size_t row_number=0;
        for(auto index:objective_rows)if(index<mission->objectives.size()){
            const auto changed=objective_texts_.find(row_number++);
            const auto& label=changed!=objective_texts_.end()?changed->second:mission->objectives[index].label_hint;
            // challenge_objective DisplayInHUD (accessor 0x8264A850) false: the objective has no row (the 1-Up's "landed sequence",
            // the tutorials' helper objectives: before this they were empty rows). INFERRED use of the RECOVERED field.
            if(mission->objectives[index].display_in_hud&&!*mission->objectives[index].display_in_hud)continue;
            if(mission->graph_group&&label.empty())continue; // a graph-grouped list's unlabeled objective (1up_sequence_anywhere)
            model.objectives.push_back(format_objective(label,mission->follow_max_distance_meters));
            const auto st=runtime_->status(index,kill_it_replay_);
            model.completed.push_back(st==missions::ObjectiveStatus::complete);
            // RECOVERED row states (native row builder, audit 2026-11-10): Disabled 1 -> APT DISABLED 4, Enabled 2 -> INACTIVE 2,
            // Active 4 -> ACTIVE 3, Complete 8 -> SUCCESS 1, Failed 16 -> FAIL 0. A mode-5 objective is Active while its sequence runs.
            model.states.push_back(st==missions::ObjectiveStatus::complete?1:st==missions::ObjectiveStatus::failed?0:st==missions::ObjectiveStatus::active?3:st==missions::ObjectiveStatus::enabled?2:4);
            model.active_rows.push_back(st==missions::ObjectiveStatus::active);
            // RECOVERED TU3 row type is carried per objective by S3MIS017, directly from the
            // retail Int16 field and constructor default. Do not infer checkbox/fraction layout
            // from FTL, Photo, Film or any mission ID.
            model.checkbox_rows.push_back(mission->objectives[index].checkbox_row);
        }
        // ==== career story ==== the retail graph's score HUD (HUD2 DPO and leaderboard components: the 1-Up's leader / run score and
        // letters, an accumulation target, contest standings) as plain rows of this box until those HUD movies are ported (HOST).
        for(const auto& row:graph_rows_){
            model.objectives.push_back(row);model.completed.push_back(false);model.states.push_back(3);model.active_rows.push_back(true);model.checkbox_rows.push_back(false);}
        return model;
    }
    assets::HudDistanceModel distance_hud_model()const{
        assets::HudDistanceModel model;
        const auto* mission=active_mission();
        if(mission&&mission->follow_max_distance_meters&&leader_distance_&&*leader_distance_>=0.f&&!follow_remaining_&&(!retail_graph_||graph_distance_meter_)){ // hidden once the leader is in FTLEndVolume
            model.visible=true;model.meters=leader_distance_;model.max_meters=mission->follow_max_distance_meters;
        }else if(mission&&mission->follow_max_distance_meters&&follow_remaining_){ // the end countdown takes the readout's place (whole seconds, red)
            model.visible=true;model.countdown=static_cast<int>(std::ceil((std::max)(0.f,*follow_remaining_)));
        }
        return model;
    }
    void populate_map(assets::ChallengeMapModel& model)const{
        const auto text=[](const std::string& value){
            const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(value.size()),nullptr,0);
            std::wstring out(static_cast<std::size_t>(n),L'\0');
            if(n)MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(value.size()),out.data(),n);
            return std::u16string(out.begin(),out.end());
        };
        model.items.clear();model.super_categories={u"ID_MAP_FILTER_CHALLENGE_ACTIVE",u"ID_MAP_FILTER_CHALLENGE_COMPLETED",u"ID_MAP_FILTER_LOCATION"};model.listings.assign(3,{});model.super_category=0;
        for(const auto& filter:catalog_.map_filters){
            assets::ChallengeMapModel::Item category;category.text=text(filter.label);category.helper=text(filter.helper);
            assets::ChallengeMapModel::Item done_category=category; // map_listing completed predicate: the career's completed challenges
            for(const auto& m:catalog_.missions){
                if(!content_browser_&&!career_available(m.id))continue;
                if((!m.start&&!anywhere(m))||m.title.empty()||m.id=="ots_ind_01")continue; // Anywhere photos: no location, started in place
                const auto match=missions::evaluate_map_filter(m,filter);
                if(!match.error.empty())throw std::runtime_error("Original map filter "+filter.id+" failed: "+match.error);
                if(!match.value.value_or(false))continue;
                // No helper text: TU3's HasHelper (826485A0) is true only for map_filter / map_listing rows (the category above).
                assets::ChallengeMapModel::Item row;row.mission_id=m.id;row.text=text(m.title);row.description=text(m.description);
                row.can_travel=anywhere(m)||m.start_district()==active_district_||!district_map(m.start_district()).empty();row.can_sign_up=row.can_travel&&entries_.startable(m);
                for(auto index:m.owned_objectives)if(index<m.objectives.size()&&!m.objectives[index].label_hint.empty())row.objectives.push_back(text(format_objective(m.objectives[index].label_hint,m.follow_max_distance_meters))); // (the Challenge Map showed the raw {0:distance.1})
                // ==== career story ==== the Kill It list, the standing and the row's icon (menu_picker SetIconState: owned / killed)
                for(const auto& line:killed_rows(m))row.killed_objectives.push_back(text(line));
                row.killable=!m.killed_it_groups.empty();row.owned=!content_browser_&&career_completed(m.id);row.killed=!content_browser_&&career_killed(m.id);
                const bool fresh=!content_browser_&&retail_career_&&retail_career_->fresh&&retail_career_->fresh(m.id);
                if(row.killed)row.icon="killed";else if(row.owned)row.icon="owned";else if(fresh)row.icon="new"; // TU3 0x826481B8
                if(retail_career_&&retail_career_->reward_preview&&!content_browser_){const auto reward=retail_career_->reward_preview(m.id);row.rewards_shown=true;row.owned_reward=reward[0];row.killed_reward=reward[1];}
                if(m.start)row.map_offset=map_offset(m.start_district(),(*m.start)[12],(*m.start)[14]); // the cursor; its ChallengeIcon is not ported
                (!content_browser_&&career_completed(m.id)?done_category:category).children.push_back(std::move(row));
            }
            if(!category.children.empty())model.listings[0].items.push_back(std::move(category));
            if(!done_category.children.empty())model.listings[1].items.push_back(std::move(done_category));
        }
        const auto lower=[](std::string v){for(auto& c:v)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return v;};
        for(const auto& d:catalog_.map_districts){ // retail listing order; destinations in another district need cross-district travel (not wired for locations yet)
            assets::ChallengeMapModel::Item district;district.text=text(d.title);district.helper=text(d.helper);
            // A location row has no helper text (HasHelper 826485A0: map_filter / map_listing only); its description and photo
            // show in the details panel (CIC, ChallengeMapScreen::location_image).
            for(const auto& location:d.locations){assets::ChallengeMapModel::Item row;row.mission_id=location.id;row.text=text(location.title);row.description=text(location.description);
                const auto world=location_world(d,location);row.can_travel=!world.empty()&&(iequals(world,active_district_)||!district_map(world).empty());
                // A skate.Park row draws no map icon: the icon block is suppressed for IsSkatePark worlds (their rows show a park screenshot).
                if(!location.id.starts_with("park:"))row.map_offset=map_offset(d.world,location.transform[12],location.transform[14]);
                row.map_icon="teleport"; // fe_locations.Icon default
                district.children.push_back(std::move(row));}
            std::stable_sort(district.children.begin(),district.children.end(),[](const auto& a,const auto& b){return a.text<b.text;});
            if(!district.children.empty())model.listings[2].items.push_back(std::move(district));
        }
        // Original map_listing progression_active/completed predicates reject
        // NoProfileFreeSkate and ProfileFreeSkate. Completed also needs genuine
        // completed challenges. Content inspection deliberately shows all data.
        if(!content_browser_){
            if(freeplay_){model.super_categories.erase(model.super_categories.begin(),model.super_categories.begin()+2);model.listings.erase(model.listings.begin(),model.listings.begin()+2);}
            else if(std::none_of(catalog_.missions.begin(),catalog_.missions.end(),[&](const auto& m){return career_completed(m.id);})){model.super_categories.erase(model.super_categories.begin()+1);model.listings.erase(model.listings.begin()+1);}
        }
        model.items=model.listings[0].items;model.selected=0;model.sub_listing=false;model.teleport_request.clear();model.signup_request=false;model.stuff_title.clear();
    }

    // ==== world streaming ==== where teleport_to(id) puts a map location (fe: / park: rows), without doing it: the first stream focus
    // of a Challenge Map arrival (the district's blocking texture load then serves the destination, not the map's spawn).
    std::optional<missions::Point> location_position(std::string_view id)const{
        for(const auto& location:catalog_.locations)if(location.id==id){const auto& s=location.transform;return missions::Point{s[12],s[13],s[14]};}
        for(const auto& d:catalog_.map_districts)for(const auto& location:d.locations)
            if(location.id==id&&iequals(location_world(d,location),active_district_)){const auto& s=location.transform;return missions::Point{s[12],s[13],s[14]};}
        return std::nullopt;
    }
    missions::Point teleport_to(std::string_view id){
        // ==== teleport-respawn ==== the district's own fe_locations rows teleport through the locator too (cTeleportManager::
        // TeleportLocalToWorldLocation 82864628, onboard 0: the map's Location rows): without the matrix the viewer fell back to its
        // HOST drop at the locator (+1 m, no Teleporting 702, no skeleton reset), which kicked a riding / airborne skater off the board.
        for(const auto& location:catalog_.locations)if(location.id==id){runtime_.reset();entries_.leave();reset();const auto& s=location.transform;teleport_matrix_=s;std::cout<<"MISSION_MAP location "<<location.id<<" locator="<<location.locator<<'\n';return {s[12],s[13],s[14]};}
        for(const auto& d:catalog_.map_districts)for(const auto& location:d.locations)if(location.id==id&&iequals(location_world(d,location),active_district_)){runtime_.reset();entries_.leave();reset();const auto& s=location.transform;teleport_matrix_=s;std::cout<<"MISSION_MAP location "<<location.id<<" locator="<<location.locator<<" district="<<location_world(d,location)<<'\n';return {s[12],s[13],s[14]};}
        const auto* m=catalog_.find(id);if(freeplay_||!m||!m->start||m->start_district()!=active_district_||(!content_browser_&&!career_available(id)))throw std::runtime_error("Invalid or locked map mission entry");
        runtime_.reset();entries_.leave();initial_=m;reset();const auto& s=*m->start;teleport_matrix_=s; // "Go there": the challenge's start (MapStartLocation / Location)
        std::cout<<"MISSION_MAP teleport "<<m->id<<" (HOST locator reset; native travel pending)\n";return {s[12],s[13],s[14]};
    }
    // ==== missions ==== FrontEndState_EndChallengeOptions OptionSelect 825F13F8 Retry: run the challenge again from its
    // authored start (the accept edge in the viewer re-places the player and the leader). The career keeps its progress.
    bool restart(std::string_view id){
        const auto* m=catalog_.find(id);if(freeplay_||!m)return false;
        if(const auto* activity=graph_flow_?next_lot_activity(*m):nullptr){ // an Own the Lot: its next activity (see accept_selected)
            std::cout<<"MISSION_ENTRY Own the Lot "<<m->id<<" starts its activity "<<activity->id<<std::endl;m=activity;}
        entries_.leave();initial_=m;reset();
        runtime_=std::make_unique<missions::ObjectiveRuntime>(*m);
        kill_it_replay_=career_completed(m->id)&&!m->killed_it_groups.empty();
        ++accepts_;completed_title_.clear();follow_remaining_.reset();leader_end_volume_reached_=false;endpoint_event_=false;result_in_=false;
        last_tick_=(std::numeric_limits<std::uint64_t>::max)();
        std::cout<<"MISSION_ENTRY retry "<<m->id<<" (objective card: "<<(kill_it_replay_?"Kill It":"Own It")<<" group)"<<'\n';return true;}
    const std::string& last_completed_id()const{return last_completed_id_;}
    bool last_completed_killed_it()const{return last_completed_killed_it_;}
    // ==== career chain ==== Quit Challenge: global/abandonchallenge (objectives_shared aa5b0744 / tutorials 5371e93a) plays
    // AudioPlayerQuitChallenge and goes to `complete` without a pass, so the career does not advance and no end screen opens.
    bool quit(){
        if(!runtime_)return false;
        const auto& m=runtime_->mission();
        std::cout<<"MISSION_QUIT "<<m.id<<" (global/abandonchallenge; quit speech "<<(m.audio_player_quit.empty()?std::string("-"):m.audio_player_quit)<<" not played)"<<std::endl;
        runtime_.reset();entries_.leave();results_.clear();completed_groups_.clear();latched_.clear();follow_remaining_.reset();leader_end_volume_reached_=false;endpoint_event_=false;result_in_=false;
        sequence_active_=false;callout_.reset();presentations_.clear();return true;}
    // ==== missions ==== SignUp.SetAutoSignUp (completion scripts, RECOVERED): the challenge whose sign-up opens after the
    // end screen's Continue. Kept pending until the viewer can route to its sign-up and open the poster (user retail
    // captures 2026-11-03: Get Your Trick On after PCU Tour, This Is How We Do It after Get Your Trick On).
    std::optional<std::string> pending_auto_signup()const{
        if(freeplay_)return std::nullopt;
        const auto id=retail_career_?retail_career_->pending_auto_signup():career_.pending_auto_signup();if(!id)return std::nullopt;
        // ==== career story ==== an Anywhere challenge has no start locator but is still the auto sign-up (milestone_1 ->
        // SetAutoSignUp(photo_anyw_11), Billboard Photo 1: it was dropped here; menu-tutorial-tsm-report.md)
        const auto* m=catalog_.find(*id);if(!m||(!m->start&&!anywhere(*m)))return std::nullopt;
        return id;
    }
    void consume_auto_signup(){if(retail_career_)retail_career_->consume_auto_signup();else (void)career_.take_auto_signup();}
    // The open sign-up poster's challenge starts (the A press; also a world-switch arrival).
    bool accept_selected(){
        if(!modal()||!entries_.selected())return false;
        owned_pending_tick_.reset();callout_.reset();presentations_.clear();testers_.clear();tester_guids_.clear();
        // ==== career story ==== an Own the Lot sign-up starts the lot's next activity (the lot's own graph is empty; INFERRED from
        // the end screen's More Activities, which re-opens the lot's sign-up: research/CAREER_STORY.md).
        const auto* chosen=entries_.selected();
        if(const auto* activity=graph_flow_?next_lot_activity(*chosen):nullptr){
            std::cout<<"MISSION_ENTRY Own the Lot "<<chosen->id<<" starts its activity "<<activity->id<<std::endl;chosen=activity;}
        const auto& mission=*chosen;
        runtime_=std::make_unique<missions::ObjectiveRuntime>(mission);career_started(mission.id);
        kill_it_replay_=career_completed(mission.id)&&!mission.killed_it_groups.empty();
        entries_.accept();++accepts_;follow_remaining_.reset();leader_end_volume_reached_=false;endpoint_event_=false;result_in_=false;sequence_active_=false;results_.clear();completed_groups_.clear();latched_.clear();completed_title_.clear();completed_names_.clear();acc_={};last_tick_=(std::numeric_limits<std::uint64_t>::max)();
        std::cout<<"MISSION_ENTRY accept "<<definition().id<<" (objective card: "<<(kill_it_replay_?"Kill It":"Own It")<<" group)"<<std::endl;return true;}
    void map_signup(std::string_view id){if(freeplay_||!entries_.open(id))throw std::runtime_error("Map challenge has no source-backed signup in this mode");std::cout<<"MISSION_ENTRY map confirmation "<<id<<'\n';}
    bool modal()const{return entries_.state()==missions::EntryController::State::confirmation;}
    // ==== career chain ==== Challenge Objectives (Career Challenge pause row): the running challenge's challenge_info (title, description,
    // objectives) in the original challenge_signup poster, read only; A or B closes it. INFERRED stand-in for the retail
    // challenge/challenge_objectives screen, which builds its panel around the same challenge_info control (its constants:
    // mChallengeInfo, mState_UpdateObjectives, ID_COMMON_BACK). The game stays paused while it is open.
    bool objectives_view_open()const{return objectives_view_;}
    void open_objectives_view(){if(runtime_){objectives_view_=true;std::cout<<"MISSION_PAUSE Challenge Objectives "<<runtime_->mission().id<<std::endl;}}
    void reset(){dropper_filter_=0;dropper_enabled_.reset();dropper_ui_=dropper_cursor_=true;endpoint_event_=false;result_in_=false;if(runtime_)runtime_->reset();owned_pending_tick_.reset();callout_.reset();presentations_.clear();requests_.clear();testers_.clear();tester_guids_.clear();results_.clear();error_.clear();last_tick_=(std::numeric_limits<std::uint64_t>::max)();completed_groups_.clear();latched_.clear();completed_names_.clear();acc_={};follow_remaining_.reset();leader_end_volume_reached_=false;endpoint_event_=false;result_in_=false;sequence_active_=false;}
    bool input(WORD buttons,bool key_accept,bool key_decline,bool paused,std::string_view scripted={},bool suppress_actions=false){
        if(freeplay_)return false;
        const auto pressed=[&](WORD bit){return (buttons&bit)&&!(previous_buttons_&bit);};
        const bool open=pressed(XINPUT_GAMEPAD_DPAD_UP)||scripted=="up"; // D-pad up only (F3 is the viewer's frame-rate cap toggle)
        const bool accept=key_accept||pressed(XINPUT_GAMEPAD_A)||scripted=="accept";
        const bool decline=key_decline||pressed(XINPUT_GAMEPAD_B)||scripted=="decline";
        previous_buttons_=buttons;
        // Continue can open the next auto-sign-up poster while A is still held.
        // Synchronize the edge latch but consume this transition tick so the
        // held button cannot accept the newly opened poster on the next tick.
        if(suppress_actions)return true;
        if(objectives_view_){if(accept||decline){objectives_view_=false;std::cout<<"MISSION_PAUSE Challenge Objectives closed"<<std::endl;}return true;}
        if(paused)return false;
        // HOST test hook (--mission-entry-input FRAME:force_objective / force_complete): TU3's debug ForceObjectiveComplete on the running
        // challenge; the completion then runs exactly as a predicate's would (presentation events, flow, career progression, end screen).
        if(runtime_&&(scripted=="force_objective"||scripted=="force_complete"||scripted=="force_kill")){
            const bool killed_it=scripted=="force_kill";
            // a score challenge (Own the Spot) on its retail graph: the score its tier needs first (the graph reads the banked points)
            if(retail_graph_&&definition().spot){const auto& d=definition();
                const double own=d.owned_point_requirement,kill=d.killed_it_groups.empty()?0.0:double(d.killed_it_groups.front().point_requirement);
                runtime_->add_group_points(0,(std::max)(killed_it?(std::max)(kill,double(d.spot->kill)):(std::max)(own,double(d.spot->own)),1.0));}
            do{
                if(!runtime_->force_next(killed_it))break;
                std::cout<<"MISSION_TEST force "<<(killed_it?"Kill It":"Owned It")<<" objective ("<<definition().id<<")"<<std::endl;
                if(!retail_graph_)take_presentation(); // with the retail state graph its managers take the events and it decides the result
            }while(scripted!="force_objective"&&!(killed_it?runtime_->killed_it_complete():runtime_->group_complete()));
            if(!retail_graph_)check_completion();return true;}
        if(modal()){
            if(decline){std::cout<<"MISSION_ENTRY decline "<<definition().id<<'\n';entries_.decline();}
            else if(accept)accept_selected();
            return true;
        }
        if(open&&park_teleport_nearby_){teleport_matrix_=park_teleports_[*park_teleport_nearby_].end;park_teleport_taken_=true;std::cout<<"TELEPORT park slot "<<*park_teleport_nearby_<<'\n';return true;}
        if(open&&teleport_nearby_){teleport_request_=teleport_nearby_->id;std::cout<<"TELEPORT sign-up "<<teleport_request_<<" -> "<<teleport_nearby_->teleport->world<<" "<<teleport_nearby_->teleport->locator<<'\n';return true;}
        if(open&&entries_.open()){std::cout<<"MISSION_ENTRY confirmation "<<definition().id<<'\n';return true;}
        return false;
    }
    // ==== worlds ==== the walk-in teleport the player signed up for (once), and its exit.
    std::string take_teleport_request(){return std::exchange(teleport_request_,{});}
    const missions::Mission::TeleportExit* teleport_exit(std::string_view id)const{const auto* m=catalog_.find(id);return m&&m->teleport?&*m->teleport:nullptr;}
    // The locator of the last teleport_to (once): a Challenge Map destination travels as TeleportLocalToWorldLocation(onboard 0).
    std::optional<std::array<float,16>> take_teleport_matrix(){return std::exchange(teleport_matrix_,std::nullopt);}
    void fill(assets::MissionEntryModel& model)const{
        model={};if(freeplay_)return;
        if(objectives_view_&&runtime_){const auto& m=runtime_->mission();model.view=assets::MissionEntryModel::View::confirmation;
            model.title=m.title;model.description=m.description;model.family=m.family;model.can_accept=false;
            const auto& objective_rows=kill_it_replay_?m.killed_it_groups.front().objectives:m.owned_objectives;
            for(auto index:objective_rows)if(index<m.objectives.size()&&!m.objectives[index].label_hint.empty())model.objectives.push_back(format_objective(m.objectives[index].label_hint,m.follow_max_distance_meters));
            return;}
        const auto* selected=entries_.selected();
        if(!selected&&park_teleport_nearby_){model.view=assets::MissionEntryModel::View::nearby;model.title="ID_COMMON_TELEPORT";return;}
        if(runtime_)return;
        if(!selected&&teleport_nearby_){model.view=assets::MissionEntryModel::View::nearby;model.title=teleport_nearby_->title;model.family=teleport_nearby_->family;return;} // the SignUpHUD's teleport prompt
        if(!selected)return;
        model.view=modal()?assets::MissionEntryModel::View::confirmation:assets::MissionEntryModel::View::nearby;
        model.title=selected->title;model.description=selected->description;model.family=selected->family;model.can_accept=!selected->objectives.empty()||retail_career_.has_value();
        // ==== career story ==== (user play 2026-11-15: "Killed Its don't exist") both lists, as the game's poster shows them:
        // the Own it rows and, for a killable challenge, the Kill it rows; the movie picks what to show from the standing.
        for(auto index:selected->owned_objectives)if(index<selected->objectives.size()&&!selected->objectives[index].label_hint.empty())model.objectives.push_back(format_objective(selected->objectives[index].label_hint,selected->follow_max_distance_meters));
        model.killed_objectives=killed_rows(*selected);
        model.killable=!selected->killed_it_groups.empty();model.owned=career_completed(selected->id);model.killed=career_killed(selected->id);
        if(retail_career_&&retail_career_->reward_preview&&!content_browser_){ // the reward lines (InitRewards): the career's board sales
            const auto reward=retail_career_->reward_preview(selected->id);model.rewards_shown=true;model.owned_reward=reward[0];model.killed_reward=reward[1];}
        // ==== career story ==== an Own the Lot's poster lists its activities (HOST: TU3's activity list is not traced); the one the
        // accept starts is marked, the completed ones too.
        if(graph_flow_&&model.objectives.empty()){
            const auto* next=next_lot_activity(*selected);
            for(const auto* activity:lot_activities(*selected))
                model.objectives.push_back((activity==next&&!career_completed(activity->id)?"> ":"")+activity->title+(career_completed(activity->id)?" (done)":""));
        }
    }
    // ==== career story ==== called at the top of the first step after an accept (before any objective is evaluated): the
    // ChallengeBridge starts the challenge's retail state graph there, so the host's own flow never runs a tick of it.
    void set_accept_hook(std::function<void()> hook){accept_hook_=std::move(hook);accept_hook_seen_=accepts_;}
    void step(missions::Point point,std::uint64_t tick,const GameplayTelemetry* telemetry=nullptr){
        if(freeplay_)return;
        if(accept_hook_&&accept_hook_seen_!=accepts_){accept_hook_seen_=accepts_;accept_hook_();}
        if(tick==last_tick_)return;last_tick_=tick;
        // ==== career story ==== Own the Spot discovery (0x8255BD38): with discovery allowed and no challenge running, the first
        // time the player is inside a spot's OTSTriggerBoundary the spot is discovered (its sign-up and map row appear)
        if(retail_career_&&retail_career_->discover&&retail_career_->discovery_allowed&&!runtime_&&!freeplay_&&retail_career_->discovery_allowed())
            for(const auto& m:catalog_.missions)if(m.spot_trigger_volume_id&&iequals(m.district,active_district_)&&!retail_career_->discovered(m.id))
                for(const auto& v:m.volumes)if(v.id==*m.spot_trigger_volume_id&&v.supported&&v.overlaps(point,point,0.3f,0.5f,1.74f)){retail_career_->discover(m.id);spot_found_=true;break;}
        entries_.update(point);last_point_=point;
        if(photographer_&&!photographer_option()){photographer_.reset();++photographer_version_;} // the challenge ended: he leaves
        const auto* was=teleport_nearby_;teleport_nearby_=nullptr;
        if(!runtime_&&!modal())for(const auto& m:catalog_.missions){
            if(!m.teleport||!iequals(m.district,active_district_)||!(content_browser_||career_available(m.id)))continue;
            for(const auto& v:m.volumes)if(v.id==m.teleport->volume&&v.supported&&v.contains(point))teleport_nearby_=&m;
        }
        if(teleport_nearby_!=was&&teleport_nearby_)std::cout<<"TELEPORT nearby "<<teleport_nearby_->id<<" ("<<teleport_nearby_->title<<")\n";
        const auto park_was=park_teleport_nearby_;park_teleport_nearby_.reset();
        if(!modal())for(std::size_t i=0;i<park_teleports_.size()&&!park_teleport_nearby_;++i){ // inside the oriented 2 x 2 x 2 box (free skate too)
            const auto& s=park_teleports_[i].start;const float d[3]{point[0]-s[12],point[1]-s[13],point[2]-s[14]};bool inside=true;
            for(int a=0;a<3;++a)inside=inside&&std::fabs(d[0]*s[4*a]+d[1]*s[4*a+1]+d[2]*s[4*a+2])<=2.f;
            if(inside)park_teleport_nearby_=i;}
        if(park_teleport_nearby_&&park_teleport_nearby_!=park_was)std::cout<<"TELEPORT park nearby slot "<<*park_teleport_nearby_<<'\n';
        if(runtime_){
            missions::Frame frame;frame.position=point;
            frame.distance_to_leader=leader_distance_;frame.distance_to_nearest_ai_skater=nearest_ai_distance_;
            frame.used_session_marker=std::exchange(marker_used_,false);
            frame.set_session_marker=std::exchange(marker_set_,false);
            if(frame.used_session_marker.value_or(false))graph_feed_.use_marker=true;
            if(frame.set_session_marker.value_or(false))graph_feed_.set_marker=true;
            frame.host=[this](std::string_view api,const std::vector<missions::NativeValue>& args){return native(api,args);};
            if(telemetry&&telemetry->tick!=telemetry_tick_){ // fresh scoring tick: every ObjectiveLocomotion/Wipeout/Tricks input is real
                telemetry_tick_=telemetry->tick;
                if(telemetry->in_sequence&&!sequence_active_){
                    sequence_trick_groups_.clear();
                    sequence_tricks_.clear();
                }
                // ==== career story ==== the scoring events the retail state graphs listen to (sequencebegin, sequencecomplete,
                // aircompleted, grindcompleted, wipeoutover): taken by the ChallengeBridge once per challenge tick
                if(telemetry->in_sequence&&!sequence_active_)graph_feed_.sequence_begin=true;
                if(telemetry->sequence_ended){graph_feed_.sequence_complete=true;graph_feed_.sequence_wiped=telemetry->sequence_wiped;graph_feed_.sequence_marker=telemetry->sequence_marker;
                    graph_feed_.sequence_score=std::trunc(telemetry->sequence_points.value_or(0.f)); // an integer in TU3 (fctidz 82DA659C)
                    graph_feed_.sequence_tricks=telemetry->sequence_tricks;graph_feed_.sequence_types=telemetry->sequence_types;graph_feed_.sequence_grind=telemetry->sequence_grind;}
                // the air's horizontal distance: from where the skater left the ground to where the air ended (HOST measure)
                if(telemetry->in_air&&!feed_in_air_)feed_air_start_=point;
                feed_in_air_=telemetry->in_air;
                if(telemetry->air_finished){graph_feed_.air_completed=true;graph_feed_.air_height=telemetry->air_height;
                    if(feed_air_start_){const double dx=point[0]-(*feed_air_start_)[0],dz=point[2]-(*feed_air_start_)[2];graph_feed_.air_distance=static_cast<float>(std::sqrt(dx*dx+dz*dz));}
                    feed_air_start_.reset();}
                if(telemetry->grind_finished_length){graph_feed_.grind_completed=true;graph_feed_.grind_length=*telemetry->grind_finished_length;}
                if(telemetry->wipeout_over.value_or(false)&&!wipeout_over_seen_)graph_feed_.wipeout_over=true;
                // ==== Hall of Meat ==== nothing is written after the tick the wipeout ended on (bail_output.hpp)
                gesturing_=telemetry->gesturing;
                bail_=telemetry->wiping_out&&!wipeout_over_seen_?telemetry->bail:missions::BailOutput{};
                if(graph_feed_.wipeout_over)last_bail_score_=bail_.score;
                wipeout_over_seen_=telemetry->wipeout_over.value_or(false);
                if(telemetry->air_finished){graph_feed_.air_distance=telemetry->air_distance;graph_feed_.air_wiped=telemetry->air_wiped;} // ==== contests ==== the scorer's own, not the HOST measure above
                sequence_active_=telemetry->in_sequence;
                frame.in_sequence=telemetry->in_sequence;frame.sequence_completed=telemetry->sequence_completed;
                frame.wiping_out=telemetry->wiping_out;frame.went_off_board=telemetry->went_off_board;
                std::set<std::string> this_frame;
                for(const auto& groups:telemetry->completed_trick_groups){
                    this_frame.insert(groups.begin(),groups.end());
                    if(completed_groups_.size()==32)completed_groups_.pop_front();
                    completed_groups_.push_back(groups);
                }
                std::set<std::string> current;for(const auto& g:completed_groups_)current.insert(g.begin(),g.end());
                if(telemetry->in_sequence||telemetry->sequence_completed){
                    sequence_trick_groups_.insert(this_frame.begin(),this_frame.end());
                    sequence_tricks_.insert(telemetry->completed_tricks.begin(),telemetry->completed_tricks.end());
                    frame.sequence_trick_groups=sequence_trick_groups_;
                    frame.sequence_tricks=sequence_tricks_;
                }
                frame.trick_groups=std::move(current);frame.trick_groups_this_frame=std::move(this_frame);
                fill_natives(*telemetry,frame);
            }
            if(evaluation_)try{results_=runtime_->update(frame);error_.clear();}catch(const std::exception& e){error_=e.what();}
            if(retail_graph_){ // ==== career story ==== the retail state graph takes the objective events and decides the outcome
                for(auto& r:runtime_->take_requests())requests_.push_back(std::move(r));
                play_presentation(1.f/60.f);
                if(telemetry)wiping_=telemetry->wiping_out;
                const auto next=status();if(next!=last_log_){std::cout<<next<<'\n';last_log_=next;}
                return;
            }
            take_presentation();
            if(!runtime_){const auto next=status();if(next!=last_log_){std::cout<<next<<'\n';last_log_=next;}return;} // the challenge failed this tick
            play_presentation(1.f/60.f);
            check_completion();
            if(runtime_&&follow_remaining_){ // one 60 Hz objective tick of the remaining timer
                *follow_remaining_-=1.f/60.f;
                if(*follow_remaining_<=0.f){
                    ++timer_ends_; // TimerHUD::UpdateTime 82663940: GlobalFEPlaySound fe timer_end (0xA2855FF0) when the countdown reaches zero
                    fail_follow("FollowTheLeaderRemainingTimer expired: eChallengeFlow.Lose");}
            }
            // Out of range (PROVISIONAL, user playtest 2026-11-03: retail fails a follower beyond FTLMaxFollowDistance).
            // No native loss path is recovered yet. A bail must not fail on its own (user report), so the check pauses
            // while the player wipes out and recovers, and needs 1 s continuously out of range.
            if(telemetry)wiping_=telemetry->wiping_out;
            if(wiping_)out_of_range_seconds_=0.f;
            else if(runtime_&&!has_failure_objectives()&&!follow_remaining_&&!leader_end_volume_reached_&&runtime_->mission().follow_max_distance_meters&&
                    leader_distance_&&*leader_distance_>*runtime_->mission().follow_max_distance_meters){
                out_of_range_seconds_+=1.f/60.f;
                if(out_of_range_seconds_>=1.f){out_of_range_seconds_=0.f;fail_follow("PROVISIONAL leader beyond FTLMaxFollowDistance for 1 s (not wiping out)");}
            }else out_of_range_seconds_=0.f;
        }
        const auto next=status();if(next!=last_log_){std::cout<<next<<'\n';last_log_=next;}
    }
    // Natives answered from the scoring telemetry (names and semantics: S2 objective_natives.rs; INFERRED for Skate 3).
    void fill_natives(const GameplayTelemetry& t,missions::Frame& frame){
        for(const auto& name:t.completed_tricks){if(completed_names_.size()==32)completed_names_.pop_front();completed_names_.push_back(name);}
        if(t.grind_finished_length){acc_.last_grind=*t.grind_finished_length;acc_.max_grind_seq=(std::max)(acc_.max_grind_seq,acc_.last_grind);acc_.total_grind_seq+=acc_.last_grind;acc_.total_grind+=acc_.last_grind;}
        if(t.sequence_points){acc_.last_sequence_points=*t.sequence_points;acc_.accumulated_points+=*t.sequence_points;}
        if(t.air_finished){acc_.air_spin=t.air_spin_degrees;acc_.air_height=t.air_height;acc_.air_flips=t.air_body_flips;}
        const auto value=[&](const char* key,double v){frame.values[key]=v;};
        const auto flag=[&](const char* key,bool v){frame.values[key]=v?1.0:0.0;frame.booleans.insert(key);};
        flag("Grind.IsGrinding",t.grinding);
        flag("ObjectiveLocomotion.IsInAir",t.in_air);
        flag("Stance.IsFakie",t.riding_fakie);
        if(t.wipeout_over)flag("Wipeout.IsWipeoutOver",*t.wipeout_over);
        frame.memberships["Tricks.BeganTrick"]=t.begun_tricks;
        frame.memberships["Tricks.BeganTrickGroup"]=t.begun_trick_groups;
        value("Grind.GetLastGrindLength",acc_.last_grind);value("Grind.GetMaxGrindLengthInSequence",(std::max)(acc_.max_grind_seq,t.grind_length));
        value("Grind.GetTotalGrindLengthInSequence",acc_.total_grind_seq+t.grind_length);value("Grind.GetTotalGrindLength",acc_.total_grind+t.grind_length);
        flag("ObjectiveAir.AirCompleted",t.air_finished);value("ObjectiveAir.GetDegreesOfSpin",acc_.air_spin);
        value("ObjectiveAir.GetCurrentDegreesOfSpin",t.current_spin_degrees);value("ObjectiveAir.GetNumBodyFlips",acc_.air_flips);value("ObjectiveAir.GetAirHeight",acc_.air_height);
        value("ObjectivePoints.GetSequencePoints",acc_.last_sequence_points);value("ObjectivePoints.GetFinishedSequenceScore",t.sequence_points.value_or(0.f));
        value("ObjectivePoints.GetAccumulatedPoints",acc_.accumulated_points);
        // INFERRED: the retail ObjectivePoints.IsSequenceNewlyCompletePoints predicate is true on
        // the one scoring-feed tick that carries a newly finished (non-tap) sequence's points.
        flag("ObjectivePoints.IsSequenceNewlyCompletePoints",t.sequence_points.has_value());
        value("ObjectiveInfo.NumUniqueTrickDone",static_cast<double>(std::set<std::string>(completed_names_.begin(),completed_names_.end()).size()));
        flag("ObjectiveGameInfo.IsOnlineGame",false);value("ObjectiveGameInfo.GetNumSkaters",1.0);
        flag("Manual.IsManualing",t.manualing);flag("Manual.IsNoseManualing",t.manualing&&t.nose_manual);flag("Manual.IsTailManualing",t.manualing&&!t.nose_manual);
        value("Manual.ManualDistance",t.manual_length);value("Manual.ManualTime",t.manual_time);
        value("Manual.NoseManualTime",t.nose_manual?t.manual_time:0.f);value("Manual.TailManualTime",t.nose_manual?0.f:t.manual_time);
        flag("ObjectiveLocomotion.IsOffBoard",t.off_board);flag("ObjectiveLocomotion.IsOnBoard",!t.off_board);flag("ObjectiveLocomotion.IsOnGround",t.on_ground);
        frame.memberships["Tricks.DidSpecificTrick"]=std::set<std::string>(completed_names_.begin(),completed_names_.end());
        frame.memberships["Tricks.DidSpecificTrickThisFrame"]=std::set<std::string>(t.completed_tricks.begin(),t.completed_tricks.end());
    }
    // Objective completion: an owned objective whose original predicate returns true is complete (latched, as a
    // cChallengeObjective leaves Active); the challenge completes when every owned objective is complete and its
    // points requirement is met (PointRequirement 0 for these). INFERRED from the S2 objective-group flow; the S3
    // challenge state graph / message handlers that also run on completion are not ported.
    void fail_challenge(std::string_view reason,const std::string& message){
        if(!runtime_)return;
        const auto& m=runtime_->mission();last_failed_id_=m.id;failed_message_=message.empty()?m.central_failed:message;failed_audio_hook_=m.audio_player_failed;++failures_;
        std::cout<<"MISSION_FAILED "<<m.id<<" ("<<reason<<")"<<std::endl;
        runtime_.reset();entries_.leave();results_.clear();completed_groups_.clear();latched_.clear();follow_remaining_.reset();leader_end_volume_reached_=false;endpoint_event_=false;result_in_=false;sequence_active_=false;callout_.reset();presentations_.clear();}
    // A running challenge that authors retail FailureObjectives (the FTL distance handlers: PCU Tour >= 100 m, Shingo >= 50 m).
    bool has_failure_objectives()const{
        if(!runtime_)return false;const auto& m=runtime_->mission();
        for(auto i:m.owned_objectives)if(i<m.objectives.size()&&!m.objectives[i].failures.empty())return true;return false;}
    void fail_follow(std::string_view reason){
        if(!runtime_)return;
        const auto& m=runtime_->mission();last_failed_id_=m.id;failed_message_=m.central_failed;failed_audio_hook_=m.audio_player_failed;++failures_;
        std::cout<<"MISSION_FAILED "<<m.id<<" ("<<reason<<")"<<'\n';
        runtime_.reset();entries_.leave();results_.clear();completed_groups_.clear();latched_.clear();follow_remaining_.reset();leader_end_volume_reached_=false;endpoint_event_=false;result_in_=false;sequence_active_=false;callout_.reset();presentations_.clear();}
    // ==== career chain ==== the objectives' presentation events (activation events, hint callbacks): 20 ShowTutorialCalloutHUD shows the
    // HAL text (arg2) in hud2/hudtutorial, 21 HideTutorialCalloutHUD hides it, 3 SpeechNoWait names a speaker / line (playback not
    // ported). Other event types (Wait 4, values above the recovered enum's Count 38) are logged and otherwise not run.
    void take_presentation(){
        if(!runtime_)return;
        for(auto& r:runtime_->take_requests())requests_.push_back(std::move(r));
        for(auto& e:runtime_->take_events()){
            if(e.event.type==missions::kNotEnoughPointsEvent||e.event.type==missions::kPointsAddedEvent)continue; // the retail graph's didnotgetenoughpoints (the host's own flow has no use for it)
            if(e.event.type==missions::kObjectiveFailedEvent){ // EvaluateFailureObjectives -> objectivefailed (0x2DB67C46)
                const auto& m=runtime_->mission();
                if(m.family=="tutorial"){ // tutorials e4473d6f: Objectives.ResetObjective(group, ObjectiveIndex, true, false)
                    for(std::size_t i=0;i<m.objectives.size();++i)if(m.objectives[i].name==e.objective){runtime_->reset_objective(i);break;}
                    std::cout<<"MISSION_OBJECTIVE failed "<<m.id<<" "<<e.objective<<" ("<<e.source<<"): reset (tutorials objectivefailed)"<<std::endl;continue;}
                // objectives_shared 94c965c0: FailAllObjectiveStatus, the failure HAL text as a modified central message (the challenge's
                // CentralMessageHALIDChallengeFailed when the handler has none), the result selector, cleanup.
                fail_challenge("objectivefailed: "+e.objective+" "+e.source+" (leader "+(leader_distance_?std::to_string(*leader_distance_):std::string("-"))
                               +" m, nearest AI "+(nearest_ai_distance_?std::to_string(*nearest_ai_distance_):std::string("-"))+" m)",e.event.arg2);
                return;
            }
            if(presentations_.empty()||presentations_.back().objective!=e.objective||presentations_.back().source!=e.source||presentations_.back().next!=0||presentations_.back().wait>0.f)
                presentations_.push_back({e.objective,e.source,{},0,0.f});
            presentations_.back().events.push_back(std::move(e.event));
        }
        play_presentation(0.f);
    }
    // ==== career chain ==== the presentation events: 20 ShowTutorialCalloutHUD shows the HAL text (arg2) in hud2/hudtutorial, 21
    // HideTutorialCalloutHUD hides it, 3 SpeechNoWait names a speaker / line (playback not ported), 4 Wait holds the group for arg1
    // seconds. Other types (values above the recovered enum's Count 38 among them) are logged and otherwise not run.
    void play_presentation(float dt){
        for(auto& g:presentations_){
            if(g.wait>0.f){g.wait-=dt;if(g.wait>0.f)continue;}
            while(g.next<g.events.size()){
                const auto& ev=g.events[g.next++];
                // ==== career story ==== the object dropper's director commands (RECOVERED enum, init 82F905D0; diy-park-report.md): 55
                // ClearObjectDropperInputFilters, 56 AddAll..., 57 RemoveObjectDropperInputFilter(name) work on E+536 (main.cpp applies
                // dropper_filter() to the editor); 53 / 54 Show / HideObjectDropperUI, 60 / 61 Disable / EnableObjectDropper, 69
                // HideObjectDropperCursor. The callout's glyph row follows the same 56 / 57 events.
                if(ev.type==55u){dropper_filter_=0;std::cout<<"MISSION_DROPPER filters cleared ("<<g.objective<<' '<<g.source<<")\n";continue;}
                if(ev.type==56u){callout_buttons_.clear();dropper_filter_=~0ull;std::cout<<"MISSION_DROPPER every input filtered ("<<g.objective<<' '<<g.source<<")\n";continue;}
                if(ev.type==57u){const auto& name=ev.arg1.empty()?ev.arg2:ev.arg1;const auto b=editor_action_button(name);if(!b.empty())callout_buttons_.push_back(b);
                    if(const int bit=editor_action_bit(name);bit>=0){dropper_filter_&=~(1ull<<bit);std::cout<<"MISSION_DROPPER "<<name<<" allowed ("<<g.objective<<' '<<g.source<<")\n";}
                    else std::cout<<"MISSION_DROPPER unknown filter "<<name<<'\n';
                    continue;}
                if(ev.type==53u||ev.type==54u){dropper_ui_=ev.type==53u;std::cout<<"MISSION_DROPPER UI "<<(dropper_ui_?"shown":"hidden")<<" ("<<g.objective<<' '<<g.source<<")\n";continue;}
                if(ev.type==60u||ev.type==61u){dropper_enabled_=ev.type==61u;std::cout<<"MISSION_DROPPER "<<(*dropper_enabled_?"enabled":"disabled")<<" ("<<g.objective<<' '<<g.source<<")\n";continue;}
                if(ev.type==69u){dropper_cursor_=false;std::cout<<"MISSION_DROPPER cursor hidden ("<<g.objective<<' '<<g.source<<")\n";continue;}
                if(ev.type==20u){if(g.source=="activate"||!callout_)callout_buttons_.clear();callout_=ev.arg2.empty()?ev.arg1:ev.arg2;std::cout<<"MISSION_CALLOUT show "<<*callout_<<" ("<<g.objective<<" "<<g.source<<")\n";}
                else if(ev.type==21u){if(callout_)std::cout<<"MISSION_CALLOUT hide ("<<g.objective<<" "<<g.source<<")\n";callout_.reset();callout_buttons_.clear();}
                else if(ev.type==3u){last_speech_=ev.arg1+" "+ev.arg2;presentation_speech_.push_back({ev.arg1,std::atoi(ev.arg2.c_str())}); // -> the game's speech (main.cpp)
                    if(speech_logged_.insert(last_speech_).second)std::cout<<"MISSION_SPEECH "<<ev.arg1<<" line "<<ev.arg2<<" ("<<g.objective<<" "<<g.source<<")\n";}
                else if(ev.type==4u){float seconds=0.f;try{seconds=std::stof(ev.arg1);}catch(...){}if(seconds>0.f){g.wait=seconds;break;}}
                // ==== career story ==== 66: show a visual indicator (arg1 its style, e.g. race_final; arg2 its name). Shingo's Turn
                // runs it on the first objective's activation, and retail shows the finish arrow from the start of the challenge
                // (the user's retail clip, 2026-11-16). The port's one mission indicator is the endpoint arrow: shown from here on.
                else if(ev.type==66u){endpoint_event_=true;std::cout<<"MISSION_ENDPOINT shown by presentation event 66 "<<ev.arg1<<' '<<ev.arg2<<" ("<<g.objective<<' '<<g.source<<")\n";}
                else std::cout<<"MISSION_PRESENTATION event "<<ev.type<<(ev.arg1.empty()?"":" "+ev.arg1)<<(ev.arg2.empty()?"":" "+ev.arg2)<<" ("<<g.objective<<" "<<g.source<<"; not run)\n";
            }
        }
        std::erase_if(presentations_,[](const PresentationGroup& g){return g.next>=g.events.size()&&g.wait<=0.f;});
    }
    // ==== career story ==== (research/CAREER_STORY.md) With the retail challenge state graph running (the deck viewer's
    // ChallengeBridge), this host still evaluates the objective predicates on the game's telemetry and presents, but the graph
    // decides: it reads the objective statuses (challenge::Managers adopts objective_runtime()), runs its own timers and result
    // states, and reports the outcome through graph_completed / graph_abandoned.
public:
    void set_retail_graph(bool on){retail_graph_=on;}
    // A ChallengeBridge drives this host's challenges (set once, by the bridge): an Own the Lot then starts its activities.
    void set_graph_flow(bool on){graph_flow_=on;}
    void set_graph_rows(std::vector<std::string> rows){graph_rows_=std::move(rows);}
    // Objectives.ChangeObjectiveText (RECOVERED 82C61010: the text replaces the objective's own, +1292): Own the Spot's current goal.
    void set_objective_text(std::size_t row,std::string text){objective_texts_[row]=std::move(text);}
    void clear_objective_texts(){objective_texts_.clear();}
    bool take_spot_found(){return std::exchange(spot_found_,false);} // cChallengeOtsDiscoveryManager +8496 (8255BE98, read by 8255BC74)
    bool retail_graph()const{return retail_graph_;}
    missions::ObjectiveRuntime* objective_runtime(){return runtime_.get();}
    // An activation event or hint the objective runtime started, handed back by the graph's managers.
    void push_presentation(const std::string& objective,const std::string& source,missions::PresentationEvent event){
        if(presentations_.empty()||presentations_.back().objective!=objective||presentations_.back().source!=source||presentations_.back().next!=0||presentations_.back().wait>0.f)
            presentations_.push_back({objective,source,{},0,0.f});
        presentations_.back().events.push_back(std::move(event));
    }
    std::optional<float> leader_distance()const{return leader_distance_;}
    bool take_leader_arrival(){return std::exchange(leader_arrival_,false);}
    // The player's scoring events since the last call (see step()).
    struct GraphFeed{bool sequence_begin{},sequence_complete{},sequence_wiped{},sequence_marker{},air_completed{},grind_completed{},wipeout_over{},use_marker{},set_marker{};
        float sequence_score{},sequence_grind{},grind_length{},air_height{},air_distance{};int sequence_tricks{};
        bool air_wiped{}; // ==== contests ==== cMsgAirCompleted.Wipedout
        std::array<std::int8_t,14> sequence_types{};}; // the ended sequence's tricks by Trick.eTrickType
    GraphFeed take_graph_feed(){return std::exchange(graph_feed_,{});}
    void set_graph_distance_meter(bool visible){graph_distance_meter_=visible;} // HUD2.Show(group, DistanceMeter, on) of the retail graph
    bool wiping()const{return wiping_;}
    std::uint64_t objective_tick()const{return last_tick_;}
    // The graph's HUD timer (HUD2.StartTimer on a ChallengeTimer): what hud2/hudtimer shows; reaching zero plays fe timer_end.
    void set_graph_timer(std::optional<float> seconds){
        if(follow_remaining_&&*follow_remaining_>0.f&&seconds&&*seconds<=0.f)++timer_ends_;
        follow_remaining_=seconds&&*seconds>0.f?seconds:std::nullopt;
    }
    // The result presentations (the central message / Owned It / Killed It edge the viewer shows, then the end screen): equal to
    // completions() on the host path; with the retail graph a win is PRESENTED when the graph shows its result and COMPLETED
    // (career, rewards) when the end screen's Continue reached the graph's `complete` state.
    std::uint64_t presented_wins()const{return presented_wins_;}
    missions::Point last_point()const{return last_point_;}
    // The graph lost (objectivefailed -> eChallengeFlow.Lose): the failure text; the challenge stays running, the graph shows
    // its results and waits for Retry / Quit.
    void graph_failed(const std::string& message){
        if(!runtime_)return;
        const auto& m=runtime_->mission();last_failed_id_=m.id;failed_message_=message.empty()?m.central_failed:message;failed_audio_hook_=m.audio_player_failed;++failures_;
        callout_.reset();presentations_.clear();result_in_=true;
        std::cout<<"MISSION_FAILED "<<m.id<<" [retail state graph]"<<std::endl;
    }
    // The graph won (HUD2.Show OwnedItHUD / KilledItHUD): the result presentation starts; the challenge stays running until
    // graph_completed.
    void graph_won(bool killed_it){
        if(!runtime_)return;
        const auto& m=runtime_->mission();
        callout_.reset();presentations_.clear();result_in_=true;
        completed_central_message_=m.central_complete;completed_audio_hook_=m.audio_player_succeed;
        last_completed_killed_it_=killed_it;last_completed_id_=m.id;++presented_wins_;
        std::cout<<"MISSION_RESULT "<<m.id<<(killed_it?" Killed It":" Owned It")<<" [retail state graph]"<<std::endl;
    }
    // AI.RepositionAI(LocalPlayerID, StartLocation ...) of a restarted challenge: the objectives start over and the viewer's
    // accept edge places the player and the leader again.
    // keep_objectives: the teleport alone, as TU3's AI.RepositionAI does it (Hall of Meat, after a bail or out of bounds).
    void graph_reposition(bool keep_objectives=false){
        if(!runtime_)return;
        if(keep_objectives){++accepts_;std::cout<<"MISSION_ENTRY back to the start "<<runtime_->mission().id<<" [retail state graph]"<<std::endl;return;}
        const auto& m=runtime_->mission();
        const std::string id=m.id;
        // ==== career story ==== the objective card's group is picked again for the new attempt (objectives_shared make_objectives
        // bcdc99d4 stores the completion type, 8090c369 binds Owned group 1 when it is Abandoned, else Killed group 1; RECOVERED,
        // hud-objective-killit-report.md): a Retry after this session's Owned / Killed result targets the Kill It group. The graph
        // records the career result only at `complete` (Continue), so this attempt's win counts too (user play 2026-11-21: the
        // retry after Owning still listed "Trick Into the Bank").
        const bool won_before=career_completed(id)||(last_completed_id_==id&&presented_wins_>0);
        kill_it_replay_=won_before&&!m.killed_it_groups.empty();
        reset();++accepts_;completed_title_.clear();
        std::cout<<"MISSION_ENTRY restart "<<id<<" [retail state graph] (objective card: "<<(kill_it_replay_?"Kill It":"Own It")<<" group)"<<std::endl;
    }
    // Challenge.CompleteChallenge(self, Owned / Killed) reached by the graph's `complete` state: the career advances and the
    // challenge ends (the result screens were the graph's).
    void graph_completed(bool killed_it){
        if(!runtime_)return;
        const auto& m=runtime_->mission();
        callout_.reset();presentations_.clear();
        const std::string id=m.id,title=m.title;
        completed_central_message_=m.central_complete;
        completed_audio_hook_=m.audio_player_succeed;
        const bool advanced=career_complete(id,killed_it);
        if(advanced||(killed_it&&career_completed(id)))accepted_career_results_.push_back({id,killed_it?1u:0u});
        last_completed_killed_it_=killed_it;
        for(const auto& reward:career_.take_rewards())std::cout<<"CAREER_REWARD "<<reward<<" (Unlock.UnlockProgressionReward; the reward unlock is not ported)"<<std::endl;
        std::cout<<"MISSION_COMPLETE "<<id<<(killed_it?" Killed It":" Owned It")<<(advanced?" (career progression applied)":" (no career change: already completed or not admissible)")<<" [retail state graph]"<<std::endl;
        // The finish arrow (event 66 / the leader in FTLEndVolume) goes with the challenge (user, 2026-11-17: it stayed up after the end).
        completed_title_=title;last_completed_id_=id;++completions_;follow_remaining_.reset();leader_end_volume_reached_=false;endpoint_event_=false;result_in_=false;runtime_.reset();entries_.leave();results_.clear();completed_groups_.clear();latched_.clear();sequence_active_=false;
    }
    // Challenge.CompleteChallenge(self, Abandoned) / a terminated challenge: it ends without a pass (a loss answered with
    // Quit, the pause menu's Quit Challenge).
    void graph_abandoned(){
        if(!runtime_)return;
        std::cout<<"MISSION_ABANDONED "<<runtime_->mission().id<<" [retail state graph]"<<std::endl;
        runtime_.reset();entries_.leave();results_.clear();completed_groups_.clear();latched_.clear();follow_remaining_.reset();leader_end_volume_reached_=false;endpoint_event_=false;result_in_=false;
        sequence_active_=false;callout_.reset();presentations_.clear();
    }
private:
    missions::BailOutput bail_;int last_bail_score_{};bool gesturing_{};std::array<float,6> pad_{}; // ==== Hall of Meat ====
    bool retail_graph_{},leader_arrival_{},graph_distance_meter_{},wipeout_over_seen_{};
    GraphFeed graph_feed_;
    std::optional<RetailCareer> retail_career_;
    bool graph_flow_{};
    std::vector<std::string> graph_rows_;
    std::map<std::size_t,std::string> objective_texts_; // by row of the objective list
    bool spot_found_=false;
    std::uint64_t dropper_filter_=0;std::optional<bool> dropper_enabled_;bool dropper_ui_=true,dropper_cursor_=true; // ==== career story ==== (play_presentation)
    std::function<void()> accept_hook_;std::uint64_t accept_hook_seen_{};
    std::uint64_t presented_wins_{};
public:
    void check_completion(){
        if(!runtime_)return;
        const auto& m=runtime_->mission();
        for(auto index:m.owned_objectives){
            if(index>=m.objectives.size())continue;
            const auto& name=m.objectives[index].name;
            if(runtime_->status(index)!=missions::ObjectiveStatus::complete)latched_.erase(name);
            else if(latched_.insert(name).second)
                std::cout<<"MISSION_OBJECTIVE complete "<<m.id<<" "<<name<<" ("<<latched_.size()<<"/"<<m.owned_objectives.size()<<")\n";
        }
        const bool killed_it=runtime_->killed_it_complete();
        if(!killed_it){
            // The retail setup selects a replay objective group based on stored completion (bcdc99d4).
            // INFERRED host default: a replay of an owned challenge targets its Kill It group.
            if(kill_it_replay_)return;
            if(!runtime_->group_complete()){owned_pending_tick_.reset();return;}
            // objectives_shared allobjectivecomplete (7c2a044f) gives a Kill It completion
            // precedence during the 0.5-second Owned Pending window. Objective ticks are 60 Hz.
            if(!m.killed_it_groups.empty()){
                if(!owned_pending_tick_)owned_pending_tick_=last_tick_;
                if(last_tick_-*owned_pending_tick_<30)return;
            }
        }
        owned_pending_tick_.reset();
        callout_.reset();presentations_.clear();
        const std::string id=m.id,title=m.title;
        completed_central_message_=m.central_complete;
        completed_audio_hook_=m.audio_player_succeed;
        const bool advanced=career_complete(id,killed_it);
        // A replay may upgrade the saved tier without repeating Observatory actions.
        if(advanced||(killed_it&&career_completed(id)))accepted_career_results_.push_back({id,killed_it?1u:0u});
        last_completed_killed_it_=killed_it;
        for(const auto& reward:career_.take_rewards())std::cout<<"CAREER_REWARD "<<reward<<" (Unlock.UnlockProgressionReward; the reward unlock is not ported)"<<std::endl;
        std::cout<<"MISSION_COMPLETE "<<id<<(killed_it?" Killed It":" Owned It")<<(advanced?" (career progression applied)":" (no career change: already completed or not admissible)")<<'\n';
        completed_title_=title;last_completed_id_=id;++completions_;++presented_wins_;follow_remaining_.reset();leader_end_volume_reached_=false;endpoint_event_=false;result_in_=false;runtime_.reset();entries_.leave();results_.clear();completed_groups_.clear();latched_.clear();sequence_active_=false;
    }
    std::string status()const{
        if(freeplay_)return "Free Play";
        if(modal())return definition().title+" | A accept | B decline";
        if(!runtime_&&teleport_nearby_&&!entries_.selected())return teleport_nearby_->title+" | D-pad Up travel";
        if(!runtime_&&!completed_title_.empty()&&!entries_.selected())return "COMPLETED: "+completed_title_;
        if(!runtime_)return entries_.selected()?definition().title+" | D-pad Up sign up":"Mission entries | skate to a start location";
        if(definition().family=="own_the_spots")return "OWN THE SPOT: "+definition().title+" | own "+std::to_string(definition().spot?int(definition().spot->own):0)+" / kill "+std::to_string(definition().spot?int(definition().spot->kill):0)+" | live scoring/admission pending";
        // Only owned objectives decide this challenge; bundled objectives of other missions (e.g. a shared Industrial
        // follow objective) may fail their own district checks without blocking it.
        const auto owned=[&](const std::string& name){const auto& m=definition();for(auto i:m.owned_objectives)if(i<m.objectives.size()&&m.objectives[i].name==name)return true;return false;};
        std::size_t blocked=0;std::string first;for(const auto& r:results_)if(!r.error.empty()&&owned(r.objective)){++blocked;if(first.empty())first=r.objective+": "+r.error;}
        return "MISSION: "+definition().title+" | objectives "+std::to_string(latched_.size())+"/"+std::to_string(definition().owned_objectives.size())
            +(blocked?" | missing gameplay APIs "+std::to_string(blocked)+" ("+first+")":"")+(error_.empty()?"":" | "+error_);
    }
    void draw(render::DebugDraw&)const{} // Original world-ribbon renderer not ported; no substitute marker art.
};
}
