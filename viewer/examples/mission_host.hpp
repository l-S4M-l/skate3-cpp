#pragma once
#include "skate3/missions/entry.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/mission_entry.hpp"
#include "skate3/assets/fe_format.hpp"
#include "skate3/assets/challenge_map.hpp"
#include "skate3/assets/hud_central.hpp"
#include "skate3/assets/hud_minimap.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/viewer/debug_viewer.hpp"
#include "presentation_director.hpp"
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
    bool in_sequence = false, wiping_out = false, wipeout_over = false;
    bool off_board = false, on_ground = false, in_air = false, grinding = false, manualing = false, nose_manual = false;
    bool riding_fakie = false, riding_switch = false, regular_stance = false, gesturing = false, last_pump_by_player = false;
    float manual_length = 0, manual_time = 0, current_spin_degrees = 0, speed = 0;
    std::optional<float> time_to_grind;  // while a grind is locked on
    std::optional<missions::Body> body;  // for the trigger volumes; none: standing where the step says
    struct Pad { float left_trigger = 0, right_trigger = 0; std::array<float,2> left{}, right{}; } pad; // 0..1, -1..1
    // The bail as its scorer puts it out (82DAE4F0): while it scores, and once more on the tick it is over.
    struct Bail {
        bool scoring = false; float score = 0, seconds = 0; int tweak = -1; // the body tweak held, -1 none
        std::array<int,25> bones; // assets::BailDamageLevel per bone, -1 unhurt
        int people = 0, vehicles = 0, props = 0; // different ones hit so far
        Bail(){bones.fill(-1);}
    };
    std::optional<Bail> bail;
    // What happened in this tick.
    struct Events {
        // a sequence ended: in a bail (wiped), by a way back to the session marker, or it is completed
        bool sequence_ended = false, sequence_wiped = false, sequence_marker = false, sequence_completed = false;
        bool went_off_board = false;
        float sequence_points = 0, sequence_grind = 0, points_awarded = 0; // the ended sequence's score, the metres ground in it; how much the score grew
        int sequence_tricks = 0, pushes = 0;
        std::array<std::int8_t,14> sequence_types{};            // the ended sequence's tricks per Trick.eTrickType
        std::set<std::string> begun_tricks, begun_trick_groups;
        std::vector<missions::Frame::Trick> tricks;             // finished tricks, no taps
        std::optional<float> grind_length, pump;                // a grind ended; a pump by the player began (its acceleration) or ended (0)
        std::optional<float> push_off;                          // a push-off in a bail finished: its strength, 0..1
        bool air_finished = false, air_wiped = false; float air_spin_degrees = 0, air_height = 0, air_distance = 0; int air_body_flips = 0;
    } events;
};
// ==== career chain ==== what the park / DMO natives read, refreshed by the viewer every tick (HOST adapters over the port's own
// park editor, live props and grind owner; the native calls themselves are the retail scripts').
struct MissionWorldView {
    // A terrain piece or a prop, placed, held or highlighted: its axes (rows 0..2, scaled as placed) and its model's local bounds;
    // `bounded` false: only `at` is known.
    struct Piece { std::uint32_t handle{}; std::uint64_t recipe{}; std::array<float,3> at{};
        std::array<std::array<float,3>,3> axes{{{1.f,0.f,0.f},{0.f,1.f,0.f},{0.f,0.f,1.f}}}; std::array<float,3> lo{}, hi{}; bool bounded=false;
        bool terrain=true;                            // false: a prop (DMO)
        int type=-1;                                  // a prop's EEntityType (dmo_physics Shape::entity_type), -1 none
        bool under_player=false;                      // a prop the skater grinds, stands on or flies over (above_prop)
        std::uint64_t guid{}; };                      // a prop's name in the scripts (one of the challenge's own: its placement's id)
    std::vector<Piece> props;                         // the challenge's own props
    std::vector<Piece> park_objects;                  // the park's DMOs (park_session::park.objects), in list order
    int quick_menu_sub{-1};                           // the editor's quick menu submenu while open (0 main, 2 colour, 3 branding, 4 style)
    bool grabbing{};                                  // off-board grab / push of a prop (PhysState_OffBoard_Pushing 502)
    std::array<float,3> player{};
    std::optional<std::array<std::uint64_t,2>> grind_guids; // the grind's spline GUIDs while grinding (GrindOutputFields +224 / +232)
    bool in_dropper{}; int fe_mode{};                 // object dropper open; its FE mode (1 free cam, 2 catalog, 3 manipulate, 4 group select)
    std::vector<Piece> held, highlighted, pieces;     // held / highlighted items (a group: all its members) and the park's placed pieces
    std::vector<std::uint32_t> people_down;           // the world scripts' people the player knocked down (lw::System::scripted_down)
};
// ==== career story ==== IsActorAboveDMO 82DA6DB8 (RECOVERED): the line from a point of the skater to 10 m below it crosses the prop's
// local box, and the ground found under that point is higher than where the line leaves the box: the prop, not the floor beneath it.
inline bool above_prop(const MissionWorldView::Piece& p,const std::array<float,3>& from,const std::array<float,3>& ground){
    if(!p.bounded)return false;
    float in=0.f,out=1.f;
    for(std::size_t i=0;i<3;++i){const auto& a=p.axes[i];const float scale=a[0]*a[0]+a[1]*a[1]+a[2]*a[2];if(scale<=0.f)return false;
        const float at=((from[0]-p.at[0])*a[0]+(from[1]-p.at[1])*a[1]+(from[2]-p.at[2])*a[2])/scale,step=-10.f*a[1]/scale;
        if(std::fabs(step)<1e-6f){if(at<p.lo[i]||at>p.hi[i])return false;continue;}
        const float t0=(p.lo[i]-at)/step,t1=(p.hi[i]-at)/step;
        in=(std::max)(in,(std::min)(t0,t1));out=(std::min)(out,(std::max)(t0,t1));if(in>out)return false;}
    return ground[1]-(from[1]-10.f*out)>.001f;}
// A placed thing in a trigger volume (terrain: adapters 0x8255D768 / 0x8255D060, RECOVERED, isinvolume-report.md): its local box, placed
// by its matrix, is in when its centre is inside (82DD87A8) or the box overlaps the volume (82DD8498). HOST: a prop's model box stands
// in for its collision volume (8255F5C0).
inline bool piece_in_volume(const missions::Volume& v,const MissionWorldView::Piece& p){
    if(!p.bounded)return v.contains(p.at);
    missions::Point c{p.at},half{};std::array<missions::Point,3> unit{};
    for(std::size_t i=0;i<3;++i){const auto& a=p.axes[i];const float mid=(p.lo[i]+p.hi[i])*.5f,len=std::sqrt(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]);
        for(std::size_t k=0;k<3;++k){c[k]+=mid*a[k];unit[i][k]=len>0.f?a[k]/len:(i==k?1.f:0.f);}
        half[i]=(p.hi[i]-p.lo[i])*.5f*len;}
    return v.contains(c)||v.overlaps_box(c,unit,half);}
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
    bool feed_in_air_=false;
    bool kill_it_replay_{};
    std::optional<int> replay_,next_replay_; // a finished challenge again from the Challenge Map (this run, the next one): 0 to own it, 1 to kill it
    std::optional<std::size_t> card_group_; // the graph's own choice for the card (HUD2.SetupObjectiveHUDData), as ObjectiveRuntime counts its groups
    std::set<std::string> latched_;   // owned objectives whose predicate has returned true
    std::optional<GameplayTelemetry> telemetry_; // the last scoring tick
    std::set<std::pair<int,int>> flown_over_; // what this air went over (ObjectiveContextual.DidAchievement)
    std::vector<std::uint64_t> grind_splines_; // the splines of the grind that runs or ran last
    std::string completed_title_;
    bool last_completed_killed_it_{};
    std::optional<std::uint64_t> owned_pending_tick_;
    // ==== career chain ==== the running challenge's presentation output: the tutorial callout (hud2/hudtutorial, event 20 / 21), the
    // lines its events have said, and the scripts' host requests.
    std::optional<std::string> callout_;
    std::string callout_picture_; // a trick's or a tutorial's name: its controller inputs are shown above the text
    // ==== career story ==== every presentation group the challenge starts, its goals' and its graph's, in one line
    // (research/PRESENTATION_DIRECTOR.md). `event_player_` plays the events that are not this host's (the ChallengeBridge).
    PresentationDirector director_;
    std::function<std::optional<PresentationDirector::Wait>(const missions::PresentationEvent&)> event_player_;
    std::vector<std::pair<std::string,int>> presentation_speech_;std::set<std::string> speech_logged_; // events 2, 3: a character's name, a speech id
    bool speaking_=false; // the game still says one
public:
    std::vector<std::pair<std::string,int>> take_presentation_speech(){return std::exchange(presentation_speech_,{});}
    void set_speaking(bool on){speaking_=on;}
private:
    std::vector<std::pair<std::string,std::vector<missions::NativeValue>>> requests_;
    std::function<std::optional<missions::NativeValue>(std::string_view,const std::vector<missions::NativeValue>&)> native_host_;
    std::function<std::optional<std::map<std::string,double>>(std::uint64_t)> shared_vars_;
    bool marker_set_{};
    bool evaluation_=true;
    MissionWorldView view_;
    std::vector<std::uint64_t> testers_;                                       // DMOs.AddDMOVolumeTester handles -> the prop's GUID
    std::string completed_central_message_, completed_audio_hook_;
    std::string failed_audio_hook_;
    bool freeplay_{};
    const WorldDirectory* worlds_{}; // ==== worlds ==== every world's map (set by the host; null keeps the University / city-maps lookup)
    // ==== worlds ==== walk-in travel: the `teleports` challenge (ChallengeType 45, Lua stategraph `teleport`) whose TeleporterTrigger
    // volume the skater is in shows the sign-up HUD; D-pad Up posts cMsgTeleporterSignUp (SignUpHUD::UpdateDPadUp 826660F0) and the
    // Lua's yes/no popup then calls Teleport.ToWorldFileLocation(TeleportExitLocation) (the viewer asks: take_teleport_request).
    const missions::Mission* teleport_nearby_{};
    std::string teleport_request_;
    bool signup_choice_=false,signup_allowed_=true,poster_accepted_=false;
    const missions::Mission* lot_game_{}; // the game picked from an Own the Lot's list: its own poster is up
    bool open_poster(std::string_view id){lot_game_=nullptr;lot_row=1;poster_accepted_=false;return entries_.open(id);}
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
    // What the Challenge Map draws for a row of `world`: the world's picture, the place `at` on it (none on a skate park's) and the rows it is
    // drawn with. ("map_portcarverton" is the map's own picture of the city.)
    void put_on_map(assets::ChallengeMapModel::Item& row,const std::string& world,const std::string& icon,const std::string& group,const std::array<float,16>* at)const{
        const auto* w=worlds_?worlds_->find(world):nullptr;
        if(w){if(w->map_texture!="map_portcarverton")row.map_texture=w->map_texture;row.map_park=w->skate_park;if(!w->package.empty()&&w->package!="-")row.map_world=w->world;}
        if(at&&!row.map_park)row.map_offset=map_offset(w?w->world:world,(*at)[12],(*at)[14]);
        if(const auto i=catalog_.map_icons.find(icon);i!=catalog_.map_icons.end())row.map_icon=i->second.picture;
        row.map_group=group;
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
    // ==== Anywhere photos ==== the camera the LB quick menu put down (matrix: X, Y, Z axes and position, column-major 16), the
    // player's last point and the bumpers (Input.IsLeft/RightBumperHeld).
    std::optional<std::array<float,16>> photographer_;
    missions::Point last_point_{};missions::Body last_body_;bool left_bumper_{},right_bumper_{};
    bool marker_used_{};
    std::uint64_t accepts_{},completions_{};bool restarted_{};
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
    std::map<std::string,std::string> event_icons_;bool minimap_=true; // what events 66 / 67 have on the round minimap (place, icon record), 15 / 16
    bool result_in_{};      // ==== career story ==== the graph showed its result (won / lost): the challenge's indicators are gone
    std::uint64_t failures_{};
    std::string last_failed_id_,failed_message_;
    int units_=1; // the player's units (0 metres, else feet) in the goals' texts and the distance meter
    // A goal's text with its own numbers in it, as cChallengeObjective's constructor makes it (82C73894). (An old bundle has no argument
    // lists; the only number its texts need is the follow distance.)
    std::string goal_text(const missions::Mission& m,const missions::Objective& goal,const std::string& text)const{
        std::istringstream list(goal.label_args.empty()&&m.follow_max_distance_meters?std::to_string(*m.follow_max_distance_meters):goal.label_args);
        std::vector<std::string> args;for(std::string arg;std::getline(list,arg,',');)args.push_back(arg);
        return args.empty()?text:assets::fe_format(text,args,units_);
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
        director_.run=[this](const auto& group,const auto& event){return present_event(group,event);};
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
    // progression graphs) in place of the packed CareerProgression: what is available / completed, completions, the auto sign-up
    // and the save snapshot all go to it (and it keeps the reward totals itself).
    struct RetailCareer {
        std::function<bool(std::string_view)> available, completed;
        std::function<bool(std::string_view)> killed; // completed as Killed It (the stored tier)
        std::function<std::array<std::uint32_t,2>(std::string_view)> reward_preview; // board sales of the Owned / Killed blocks
        std::function<bool(std::string_view,bool)> complete; // (id, killed it) -> the career advanced
        std::function<std::optional<std::string>()> pending_auto_signup;
        std::function<void()> consume_auto_signup;
        std::function<missions::CareerProgression::Snapshot()> snapshot;
        // Own the Spot discovery (retail_career.hpp): allowed by the story, and per spot once the player has been in it
        std::function<bool()> discovery_allowed;
        std::function<bool(std::string_view)> discovered;
        std::function<void(std::string_view)> discover;
        std::function<void(std::string_view)> started; // a challenge begins: it is no longer "new" on the Challenge Map (TU3 0x827CD038)
        std::function<bool(std::string_view)> fresh;   // offered and never started
        std::function<bool()> object_dropper;          // the story has given the player the object dropper and skate.Park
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
    // What the profile or a pack has unlocked (UnlockablesBackEnd 82503AE0). HOST: only the career keeps its places locked, Free Play has them all.
    std::function<bool(std::uint32_t category,std::uint32_t id)> unlock_query;
    bool unlocked(std::uint32_t category,std::uint32_t id)const{return !id||content_browser_||freeplay_||!unlock_query||unlock_query(category,id);}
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
    void career_started(std::string_view id){if(retail_career_&&retail_career_->started)retail_career_->started(id);}
    // ==== career story ==== completed as Killed It (the stored tier; the packed career does not keep it)
    bool career_killed(std::string_view id)const{return retail_career_&&retail_career_->killed&&retail_career_->killed(id);}
    bool career_fresh(std::string_view id)const{return !content_browser_&&retail_career_&&retail_career_->fresh&&retail_career_->fresh(id);}
    // Every challenge's standing in one string: another one, and the Challenge Map's rows are out of date.
    std::string career_standing()const{std::string out;for(const auto& m:catalog_.missions)out+=static_cast<char>('0'+career_available(m.id)+2*career_completed(m.id)+4*career_killed(m.id)+8*career_fresh(m.id));
        for(const auto& d:catalog_.map_districts)for(const auto& l:d.locations)if(l.unlock)out+=unlocked(l.unlock_category,l.unlock)?'+':'-';
        return out;}
    // The Challenge Map asks how a finished challenge is to be played again (82648C28: one with a Kill It list, not a race).
    bool asks_replay(std::string_view id)const{const auto* m=catalog_.find(id);return m&&career_completed(id)&&m->challenge_type!=19&&!m->killed_it_groups.empty();}
    std::optional<int> replay_type()const{return runtime_?replay_:std::nullopt;} // Challenge.IsReplayingChallenge, Progression.GetDesiredReplayType
    // What the sign-up poster and the map list for owning a challenge, or for killing it.
    std::vector<std::string> goal_rows(const missions::Mission& m,bool kill)const{
        std::vector<std::string> out;
        if(!m.poster_goals||(kill&&m.killed_it_groups.empty()&&m.kill_line.empty()))return out;
        if(const auto& line=kill?m.kill_line:m.own_line;!line.empty())return {line};
        for(const auto index:kill?m.killed_it_groups.front().objectives:m.owned_objectives)
            if(index<m.objectives.size()&&!m.objectives[index].label_hint.empty()&&m.objectives[index].display_in_hud.value_or(true))
                out.push_back(goal_text(m,m.objectives[index],m.objectives[index].label_hint));
        return out;
    }
    static bool killable(const missions::Mission& m){return m.challenge_type==19||!m.killed_it_groups.empty();} // 827CDA70: a race, or a Kill It list
    bool career_complete(std::string_view id,bool killed_it){return retail_career_?retail_career_->complete(id,killed_it):career_.complete(id);}
    missions::CareerProgression::Snapshot career_snapshot() const { return retail_career_?retail_career_->snapshot():career_.snapshot(); }
    // ==== career chain ==== SKATER.P RewardData totals (board sales / cash) into the career's kind 0 / 4 / 5 triggers (the board-sales
    // milestones: milestone_01_complete at 15000 opens photo_anyw_11). Fires what now holds; true when the career changed.
    bool career_rewards(std::uint64_t board_sales,std::uint64_t cash,std::uint64_t lifetime_cash){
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
    // The list an Own the Lot's sign shows (825EED48): its games by kind, in the lot's order within one, with an empty place for the heading in
    // front of each kind. Nothing for any other challenge.
    std::vector<const missions::Mission*> lot_rows(const missions::Mission& lot)const{
        auto games=graph_flow_?lot_activities(lot):std::vector<const missions::Mission*>{};
        std::stable_sort(games.begin(),games.end(),[](const auto* a,const auto* b){return a->lot_activity_kind<b->lot_activity_kind;});
        std::vector<const missions::Mission*> rows;
        for(const auto* game:games){if(rows.empty()||rows.back()->lot_activity_kind!=game->lot_activity_kind)rows.push_back(nullptr);rows.push_back(game);}
        return rows;}
    std::size_t lot_row=1; // where the list's menu stands (the movie says it; it begins on the first game, under a heading)
    const missions::Mission* lot_game()const{return lot_game_;}
    const missions::Mission* lot_choice()const{ // the game under it; none while anything but a list is up
        if(!modal()||lot_game_)return nullptr;
        const auto rows=lot_rows(definition());return lot_row<rows.size()?rows[lot_row]:nullptr;}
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
    // ==== career story ==== the last accept restarted the challenge whose retail graph runs: the graph moves everyone itself.
    bool restarted()const{return restarted_;}
    // The follow countdown (seconds left) while it runs; leader_arrived() starts it once per attempt.
    std::optional<float> follow_remaining()const{return follow_remaining_;}
    bool leader_reached_end_volume()const{return leader_end_volume_reached_;}
    bool endpoint_shown()const{return endpoint_event_;} // presentation event 66 ran: the finish indicator is up
    // ==== career story ==== (user 2026-11-17: "the ending arrow doesnt dissapear after the mission is over") the finish arrow is drawn from event 66
    // or the leader's arrival until the challenge has its result (the graph's win / loss; INFERRED: retail's challenge asset group, which holds
    // the indicator, goes with the challenge's end), and never after the challenge ended.
    bool finish_arrow_shown()const{return runtime_&&!result_in_&&(leader_end_volume_reached_||endpoint_event_);}
    bool follow_active()const{return runtime_!=nullptr;} // a challenge is running (its endpoint indicator is up)
    // The guide lines (VisualIndicators) of one of the running challenge's goals are up.
    bool guides_up(std::size_t objective)const{return runtime_&&runtime_->guides_up(objective);}
    bool leader_inside_end_volume(const missions::Point& position)const{
        const auto* mission=active_mission();if(!mission||!mission->follow_end_volume_id)return false;
        for(const auto& volume:mission->volumes)if(volume.id==*mission->follow_end_volume_id)return volume.overlaps(position);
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
    const std::string& last_failed_id()const{return last_failed_id_;}
    const std::string& failed_message()const{return failed_message_;}
    std::uint64_t completions()const{return completions_;} // MISSION_COMPLETE count (the central message edge)
    std::string central_complete_message()const{return completed_central_message_;}
    std::string central_complete_audio_hook()const{return completed_audio_hook_;}
    std::string central_failed_audio_hook()const{return failed_audio_hook_;}
    std::optional<int> follow_indicator()const{return runtime_?runtime_->follow_indicator():std::nullopt;}
    void set_leader_telemetry(std::optional<float> leader,std::optional<float> nearest_ai){leader_distance_=leader;nearest_ai_distance_=nearest_ai;}
    // Objectives.SetEvaluationStatus: false holds the objective group (scripts not run) - a follow challenge before its countdown ends.
    void set_objective_evaluation(bool on){evaluation_=on;} // the host's own flow; a retail graph switches its groups itself
    const std::vector<missions::PredicateResult>& objective_results()const{return results_;}
    void note_session_marker_used(){marker_used_=true;}
    // ==== Anywhere photos ==== (photo_anyw_*: Billboard / Ad photos). Retail: started from the Challenge Map where the player is; the LB
    // quick menu's B row reads ID_PHONELIST_PLACE_PHOTOGRAPHER while HUDComponents.GetPhoneListCanShowPhotographerOption is true
    // (hudphonelist.apt, RECOVERED) and puts down the camera (AnywherePhotoManager): its place is the player's own (position +48, forward
    // +32 of his transform), shown by the location indicator "anywhere_photo"; nobody appears there.
    static bool anywhere(const missions::Mission& m){return m.family=="anywhere_photos"||m.family=="anywhere_films";} // no location: started in place (the Anywhere photos, the teammates' team films)
    bool photographer_option()const{return runtime_&&runtime_->mission().family=="anywhere_photos";}
    const std::optional<std::array<float,16>>& photographer()const{return photographer_;}
    void set_bumpers(bool left,bool right){left_bumper_=left;right_bumper_=right;}
    void place_photographer(const missions::Point& at,float heading){
        if(!photographer_option())return;
        const float c=std::cos(heading),s=std::sin(heading);
        photographer_=std::array<float,16>{c,0.f,-s,0.f, 0.f,1.f,0.f,0.f, s,0.f,c,0.f, at[0],at[1],at[2],1.f};
        std::cout<<"ANYWHERE_PHOTO camera placed at "<<at[0]<<','<<at[1]<<','<<at[2]<<" heading "<<heading<<" ("<<runtime_->mission().id<<")"<<std::endl;}
    // A Challenge Map selection of an Anywhere challenge starts it where the player is (no location to travel to).
    bool start_anywhere(std::string_view id,int replay=-1){
        const auto* m=catalog_.find(id);if(freeplay_||!m||!anywhere(*m)||(!content_browser_&&!career_available(id)))return false;
        entries_.leave();initial_=m;plan_replay(replay);start_run(*m);
        photographer_.reset();
        std::cout<<"MISSION_ENTRY anywhere "<<m->id<<" ("<<m->title<<"): place the photographer (LB + B)"<<std::endl;return true;}
    bool is_anywhere(std::string_view id)const{const auto* m=catalog_.find(id);return m&&anywhere(*m);}
    void note_session_marker_set(){marker_set_=true;} // ==== career chain ==== ObjectiveSessionMarker.JustSetSessionMarker (cMsgSetMarker)
    // ==== career chain ==== the host's answers to the park / DMO natives (DMOs.*, ObjectDropper.*, Terrain.*, Grind.IsGrindingGUID).
    void set_native_host(std::function<std::optional<missions::NativeValue>(std::string_view,const std::vector<missions::NativeValue>&)> host){native_host_=std::move(host);}
    // ==== career story ==== the variables of a world script of the challenge (challenge::WorldScripts::shared)
    void set_shared_vars(std::function<std::optional<std::map<std::string,double>>(std::uint64_t)> vars){shared_vars_=std::move(vars);}
    void set_world_view(MissionWorldView v){view_=std::move(v);}
    const MissionWorldView& world_view()const{return view_;}
    // The park / DMO natives answered from the world view (Frame::host when the viewer sets no other host): research/CAREER_CHAIN.md 6.
    // A placed thing in a trigger volume of the running challenge (script volumes included); nullopt when unknown / unsupported.
    std::optional<bool> in_volume(std::uint64_t id,const MissionWorldView::Piece& p)const{
        const auto* mission=active_mission();if(!mission)return std::nullopt;
        for(const auto& v:mission->volumes)if(v.id==id){if(!v.supported)return std::nullopt;
            static std::set<std::uint64_t> told;if(told.insert(id).second)std::cout<<"MISSION_VOLUME "<<v.name<<" ("<<id<<") centre "<<v.center[0]<<','<<v.center[1]<<','<<v.center[2]<<" half "<<v.half[0]<<','<<v.half[1]<<','<<v.half[2]<<'\n';
            try{return piece_in_volume(v,p);}catch(const std::exception&){return std::nullopt;}}
        {static std::set<std::uint64_t> missing;if(missing.insert(id).second){std::cout<<"MISSION_VOLUME "<<id<<" is not among the challenge's "<<mission->volumes.size()<<" volumes:";
            for(const auto& v:mission->volumes)std::cout<<' '<<v.name<<'='<<v.id<<(v.supported?"":"(unsupported)")<<'@'<<v.center[0]<<','<<v.center[1]<<','<<v.center[2];std::cout<<'\n';}}
        return std::nullopt;}
    // DMOs.IsOnDMO 82C64DD8 / IsOverDMO 82C64EB8 (RECOVERED): a prop of that EEntityType under the skater, who is in the air (over) or not (on).
    bool at_prop(int type,bool over)const{
        if(!telemetry_||telemetry_->in_air!=over)return false;
        const auto here=[&](const MissionWorldView::Piece& p){return p.under_player&&p.type==type;};
        return std::any_of(view_.props.begin(),view_.props.end(),here)||std::any_of(view_.park_objects.begin(),view_.park_objects.end(),here);}
    std::optional<missions::NativeValue> native(std::string_view api,const std::vector<missions::NativeValue>& args){
        using V=missions::NativeValue;
        // ==== Anywhere photos ==== TU3 AnywherePhotoManager; the distance (82568300) is -1 without a camera
        if(api=="AnywherePhoto.HasUserPlacedPhotographer")return V{photographer_.has_value()};
        if(api=="AnywherePhoto.GetDistanceToPhotographer"){
            if(!photographer_)return V{-1.0};
            const auto& m=*photographer_;const double dx=last_point_[0]-m[12],dy=last_point_[1]-m[13],dz=last_point_[2]-m[14];
            return V{std::sqrt(dx*dx+dy*dy+dz*dz)};}
        const auto text=[&](std::size_t i)->std::string{if(i>=args.size())return {};if(const auto* s=std::get_if<std::string>(&args[i]))return *s;
            if(const auto* d=std::get_if<double>(&args[i])){std::ostringstream o;o<<std::setprecision(17)<<*d;return o.str();}return {};};
        const auto number=[&](std::size_t i)->double{if(i>=args.size())return 0.;if(const auto* d=std::get_if<double>(&args[i]))return *d;if(const auto* s=std::get_if<std::string>(&args[i]))try{return std::stod(*s);}catch(...){}return 0.;};
        const auto u64=[&](std::size_t i)->std::uint64_t{const auto t=text(i);try{return std::stoull(t);}catch(...){return 0;}};
        if(api.starts_with("Input.")){ // held at least as far as the first argument asks (82C63310, 82C63430, 82C639E0)
            const auto what=api.substr(6);const auto pad=telemetry_?telemetry_->pad:GameplayTelemetry::Pad{};
            const auto held=[&](float at){return V{at>=number(0)};};
            if(what=="IsLeftBumperHeld")return V{left_bumper_};
            if(what=="IsRightBumperHeld")return V{right_bumper_};
            if(what=="IsLeftTriggerHeld")return held(pad.left_trigger);
            if(what=="IsRightTriggerHeld")return held(pad.right_trigger);
            if(what=="IsLeftStickHeld")return held(std::hypot(pad.left[0],pad.left[1]));
            if(what=="IsRightStickHeld")return held(std::hypot(pad.right[0],pad.right[1]));
            if(what=="GetRawLeftStickXValue")return V{double{pad.left[0]}};
            if(what=="GetRawLeftStickYValue")return V{double{pad.left[1]}};
            if(what=="GetRawRightStickXValue")return V{double{pad.right[0]}};
            if(what=="GetRawRightStickYValue")return V{double{pad.right[1]}};
        }
        if(api.starts_with("ObjectiveHOM.")){ // the bail as it is scored; outside one nothing is hurt and nothing counts
            const auto what=api.substr(13);const auto bail=telemetry_&&telemetry_->bail?*telemetry_->bail:GameplayTelemetry::Bail{};
            const auto bones=[&](auto&& test){return V{static_cast<double>(std::count_if(bail.bones.begin(),bail.bones.end(),test))};};
            if(what=="GetScore")return V{double{bail.score}};
            if(what=="GetWipeoutDuration")return V{double{bail.seconds}};
            if(what=="GetNumPedestriansHit")return V{static_cast<double>(bail.people)};
            if(what=="GetNumVehiclesHit")return V{static_cast<double>(bail.vehicles)};
            if(what=="GetNumDMOsHit")return V{static_cast<double>(bail.props)};
            if(what=="GetBoneState"){const auto bone=static_cast<std::size_t>(number(0));return V{bone<bail.bones.size()?static_cast<double>(bail.bones[bone]):-1.0};}
            if(what=="GetNumBonesAtDamageLevel")return bones([&](int level){return level==number(0);});
            if(what=="GetNumBonesGTOEDamageLevel")return bones([&](int level){return level>=number(0);});
            if(what=="DidSpecificBodyTweakThisFrame")return V{bail.tweak>=0&&bail.tweak==number(0)};
            const auto push_off=telemetry_?telemetry_->events.push_off:std::nullopt;
            if(what=="DidPushOffThisFrame")return V{push_off.has_value()};
            if(what=="GetPushOffScore")return V{double{push_off.value_or(0.f)}};
        }
        // ---- props. HOST: a park prop's handle and GUID in the scripts are its serial.
        const auto prop_of=[&](std::uint64_t guid)->const MissionWorldView::Piece*{
            for(const auto* list:{&view_.props,&view_.park_objects})for(const auto& p:*list)if(guid&&p.guid==guid)return &p;
            return nullptr;};
        if(api=="Dmo.GetGuid")return V{text(0)};
        if(api=="DMOs.AddDMOVolumeTester"){if(!prop_of(u64(0)))return V{-1.}; // 8255F458: nothing has that GUID
            testers_.push_back(u64(0));return V{static_cast<double>(testers_.size()-1)};}
        const auto tester_prop=[&]{const auto id=number(0);return id>=0&&id<static_cast<double>(testers_.size())?prop_of(testers_[static_cast<std::size_t>(id)]):nullptr;};
        const auto answer=[](std::optional<bool> in){return in?std::optional<V>{*in}:std::nullopt;};
        const auto handle=[&]{const auto id=number(0);return id>0?static_cast<std::uint32_t>(id):0u;}; // (the ids are -1 for "none")
        if(api=="Pedestrian.GetState")return V{std::find(view_.people_down.begin(),view_.people_down.end(),handle())!=view_.people_down.end()?1.:0.}; // ePedestrianState KnockDown, Idle
        if(api=="DMOs.IsDMOTesterReady")return V{true}; // the tester adapter's slot 28 (822FF890) answers true for every tester, also one whose prop is gone
        if(api=="DMOs.IsDMOInVolume"){const auto* p=tester_prop();return p?answer(in_volume(u64(1),*p)):V{false};}
        if(api=="DMOs.ReleaseDMOVolumeTester")return V{true};
        if(api=="DMOs.IsGrabbingDMO")return V{view_.grabbing};
        if(api=="DMOs.IsTemporaryDMOInVolume"){ // a held (temporary) or placed DMO by its dropper handle
            for(const auto* list:{&view_.held,&view_.park_objects})for(const auto& p:*list)if(p.handle==handle()&&p.handle)return answer(in_volume(u64(1),p));
            return V{false};}
        if(api=="DMOs.IsOverDMO"||api=="DMOs.IsOnDMO")return V{at_prop(static_cast<int>(number(0)),api=="DMOs.IsOverDMO")};
        if(api=="ObjectDropper.IsInDropper")return V{view_.in_dropper};
        if(api=="ObjectDropper.IsInFreeCamMode")return V{view_.in_dropper&&view_.fe_mode==1};
        if(api=="ObjectDropper.IsInCatalogMode")return V{view_.in_dropper&&view_.fe_mode==2};
        if(api=="ObjectDropper.IsInManipulateMode")return V{view_.in_dropper&&view_.fe_mode==3};
        if(api=="ObjectDropper.IsInGroupSelectMode")return V{view_.in_dropper&&view_.fe_mode==4};
        if(api=="ObjectDropper.IsInQuickMenu")return V{view_.in_dropper&&view_.quick_menu_sub>=0};
        if(api=="ObjectDropper.IsInVisualCustomization")return V{view_.in_dropper&&view_.quick_menu_sub==2}; // 825CCC58: the colour submenu alone
        const auto has_model=[&](const std::vector<MissionWorldView::Piece>& list){const auto m=u64(0);return std::any_of(list.begin(),list.end(),[&](const auto& p){return p.recipe==m;});};
        if(api=="ObjectDropper.IsHoldingItemOfModelID")return V{has_model(view_.held)};
        if(api=="ObjectDropper.IsHighlightingItemOfModelID")return V{has_model(view_.highlighted)};
        if(api=="ObjectDropper.GetNumberOfItemsSelected")return V{static_cast<double>(view_.held.size())};
        if(api=="ObjectDropper.GetNumberOfItemsHighlighted")return V{static_cast<double>(view_.highlighted.size())};
        const auto item_id=[&](const std::vector<MissionWorldView::Piece>& list,bool terrain){ // the n-th item's id (from 0); -1: none there, or of the other kind
            const auto n=number(0);const auto* p=n>=0&&n<static_cast<double>(list.size())?&list[static_cast<std::size_t>(n)]:nullptr;
            return V{p&&p->terrain==terrain?static_cast<double>(p->handle):-1.};};
        if(api=="ObjectDropper.GetSelectedItemTerrainID")return item_id(view_.held,true);           // 825CD678
        if(api=="ObjectDropper.GetSelectedItemObjectID")return item_id(view_.held,false);           // 825CD738
        if(api=="ObjectDropper.GetHighlightedItemTerrainID")return item_id(view_.highlighted,true); // 825CD7F8
        if(api=="Terrain.IsInVolume"){
            const auto id=handle();const auto volume=u64(1);
            for(const auto* list:{&view_.held,&view_.pieces})for(const auto& p:*list)if(id&&p.handle==id){const auto in=in_volume(volume,p);
                if(in){static std::map<std::uint64_t,bool> last;auto& was=last.try_emplace(volume,!*in).first->second;
                    if(was!=*in){was=*in;std::cout<<"MISSION_VOLUME piece "<<id<<(*in?" in ":" not in ")<<volume<<'\n';}}
                return answer(in);}
            {static std::uint32_t told=~0u;if(told!=id){told=id;std::cout<<"MISSION_VOLUME Terrain.IsInVolume: no piece "<<id<<" held or placed ("<<view_.held.size()<<" held";
                for(const auto& h:view_.held)std::cout<<' '<<h.handle;std::cout<<")\n";}}
            return V{false};}
        if(api=="Grind.IsGrindingGUID"){const auto g=u64(0);return V{view_.grind_guids&&((*view_.grind_guids)[0]==g||(*view_.grind_guids)[1]==g)};}
        if(api=="WorldScripting.GetSharedVars"&&shared_vars_){ // 82D03FF0: nil when no script of that id is loaded
            if(auto vars=shared_vars_(u64(0)))return V{std::move(*vars)};
            return V{};}
        if(native_host_)return native_host_(api,args);
        return std::nullopt;
    }
    // The tutorial callout text id to show (nullopt = hidden) with its picture's name, and the scripts' side-effect requests since the last call.
    const std::optional<std::string>& callout()const{return callout_;}
    const std::string& callout_picture()const{return callout_picture_;}
    // The action's E+536 bit (research/park_editor/fe.md 6.2, the table order at 0x8302C56C), -1 for an unknown name.
    static int editor_action_bit(std::string_view a){
        static constexpr std::string_view names[]{"General_Back","General_QuickMenu","General_Delete","General_NewObject","Manipulate_Place","Manipulate_Rotate",
            "Manipulate_LockAxesLR","Manipulate_LockAxesUD","Manipulate_Reset","Manipulate_PlaceAndClone","Catalog_Browse","Catalog_Select","FreeCam_PickUp",
            "FreeCam_GroupSelect","FreeCam_Clone","GroupSelect_Confirm","GroupSelect_Add","GroupSelect_Remove","GroupSelect_Clone","General_Pan","General_Elevate",
            "QuickMenu_Color","QuickMenu_Options","QuickMenu_Copy","QuickMenu_Paste","QuickMenu_Undo","QuickMenu_Redo","QuickMenu_Back","QuickMenu_Style",
            "QuickMenu_Branding","ColorMenu_Select","ColorMenu_Apply","ColorMenu_Back","ColorMenu_ApplyAll","General_AdvancedModifier"};
        for(int i=0;i<static_cast<int>(std::size(names));++i)if(names[i]==a)return i;
        return -1;}
    // ==== career story ==== the running challenge's control of the object dropper (see present_event)
    void dropper_entered(){if(runtime_){dropper_filter_=~0ull;std::cout<<"MISSION_DROPPER entered in a challenge: every input filtered (E+536 = -1)\n";}} // FE state 53 OnEnter
    std::uint64_t dropper_filter()const{return runtime_?dropper_filter_:0;}
    bool dropper_in_challenge()const{return runtime_!=nullptr;}
    bool dropper_takes_props()const{return !runtime_||runtime_->mission().editor_takes_props;}
    std::optional<std::array<float,16>> dropper_exit()const{ // nullopt: the park's start
        if(!runtime_||runtime_->mission().editor_exit.empty())return std::nullopt;
        return catalog_.place(runtime_->mission(),runtime_->mission().editor_exit);}
    // The LB quick menu's object dropper (82668EB8): in a challenge that allows it, unless its events have switched it off (60 / 61);
    // in the career once the story has given it (827CE400).
    bool dropper_allowed()const{
        if(runtime_)return runtime_->mission().object_dropper&&dropper_enabled_!=false;
        return freeplay_||!retail_career_||!retail_career_->object_dropper||retail_career_->object_dropper();}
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
        return mission.challenge_start || !mission.signup_district.empty() ? mission.challenge_start : mission.arrival ? mission.arrival : mission.start;
    }
    std::optional<std::array<float,16>> active_leader_spawn_transform()const{
        if(!runtime_)return std::nullopt;
        return runtime_->mission().leader_start;
    }
    std::string active_description()const{return runtime_?runtime_->mission().description:std::string{};}
    // The goal card, up while the challenge's graph has it up (HUD2.Show(group, ObjectiveHUD, on)). RECOVERED: research/OBJECTIVE_ENGINE.md
    assets::HudObjectiveModel objective_hud_model()const{
        assets::HudObjectiveModel model;
        const auto* mission=active_mission();if(!mission)return model;
        model.visible=!retail_graph_||graph_card_||!graph_rows_.empty();model.activity_title=mission->title;
        model.skatepark_tutorial=mission->object_dropper; // Mission.IsInSkateParkTutorial 825C0550
        const auto group=card_group();const auto& goals=runtime_->group_objectives(group);
        model.set_ups=runtime_->card_set_ups(group);
        for(const auto place:runtime_->shown_goals(group,4)){
            const auto& goal=mission->objectives[goals[place]];
            model.objectives.push_back(goal_text(*mission,goal,runtime_->group_text(group,place)));
            const auto st=runtime_->group_status(group,place);
            // RECOVERED row states (native row builder, audit 2026-11-10): Disabled 1 -> APT DISABLED 4, Enabled 2 -> INACTIVE 2,
            // Active 4 -> ACTIVE 3, Complete 8 -> SUCCESS 1, Failed 16 -> FAIL 0. A mode-5 objective is Active while its sequence runs.
            model.states.push_back(st==missions::ObjectiveStatus::complete?1:st==missions::ObjectiveStatus::failed?0:st==missions::ObjectiveStatus::active?3:st==missions::ObjectiveStatus::enabled?2:4);
            // RECOVERED TU3 row type is carried per objective by S3MIS017, directly from the
            // retail Int16 field and constructor default. Do not infer checkbox/fraction layout
            // from FTL, Photo, Film or any mission ID.
            model.checkbox_rows.push_back(goal.checkbox_row);
            model.fractions.push_back({runtime_->group_fraction(group,place),goal.fraction_total});
        }
        // ==== career story ==== the retail graph's score HUD (HUD2 DPO and leaderboard components: the 1-Up's leader / run score and
        // letters, an accumulation target, contest standings) as plain rows of this box until those HUD movies are ported (HOST).
        for(const auto& row:graph_rows_){
            model.objectives.push_back(row);model.states.push_back(3);model.checkbox_rows.push_back(false);model.fractions.emplace_back();}
        return model;
    }
    assets::HudDistanceModel distance_hud_model()const{
        assets::HudDistanceModel model;
        const auto* mission=active_mission();
        if(mission&&mission->follow_max_distance_meters&&leader_distance_&&*leader_distance_>=0.f&&!follow_remaining_&&(!retail_graph_||graph_distance_meter_)){ // hidden once the leader is in FTLEndVolume
            model.visible=true;model.meters=leader_distance_;model.max_meters=mission->follow_max_distance_meters;model.units=units_;
        }
        return model;
    }
    void set_units(int units){units_=units;}
    int units()const{return units_;}
    // A challenge's description: a teammate's photo or film names that teammate ("Get a photo of {0:TEAMMATE}", 824FEAB8), on the
    // map (826448D8) and on the poster (825BC368). `teammates`: the team's names.
    static std::string described(const missions::Mission& m,const std::vector<std::string>& teammates){
        const auto mate=static_cast<std::size_t>(m.teammate);
        return mate?assets::fe_format(m.description,std::vector<std::string>(4,mate<=teammates.size()&&!teammates[mate-1].empty()?teammates[mate-1]:"Teammate")):m.description;
    }
    void populate_map(assets::ChallengeMapModel& model,const std::vector<std::string>& teammates={})const{
        const auto text=[](const std::string& value){
            const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(value.size()),nullptr,0);
            std::wstring out(static_cast<std::size_t>(n),L'\0');
            if(n)MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),static_cast<int>(value.size()),out.data(),n);
            return std::u16string(out.begin(),out.end());
        };
        if(worlds_)for(const auto& w:worlds_->worlds())if(!w.map_texture.empty())model.map_textures.insert(w.map_texture);
        model.items.clear();model.super_categories={u"ID_MAP_FILTER_CHALLENGE_ACTIVE",u"ID_MAP_FILTER_CHALLENGE_COMPLETED",u"ID_MAP_FILTER_LOCATION"};model.listings.assign(3,{});model.super_category=0;
        // The original's order (82647B80): by the rows' groups, never started ones first, then the titles by the place of their letters in the game's
        // own sorting text (SortAsciiStringCompare 8290F0A8; one that is not in it comes last). A group has its heading above it when the list has
        // several, or always shows them (82647EA0).
        struct Row{const missions::MapCategory* group;bool old;std::string_view title;assets::ChallengeMapModel::Item item;};
        const auto heading=[&](const std::string& value){assets::ChallengeMapModel::Item item;item.text=text(value);item.header=true;item.selectable=false;return item;};
        const auto listed=[&](std::vector<Row> rows,bool headed){
            const auto& letters=catalog_.sort_order;
            const auto place=[&](char c){return letters.empty()?static_cast<std::size_t>(static_cast<unsigned char>(c)):letters.find(c);};
            std::stable_sort(rows.begin(),rows.end(),[&](const Row& a,const Row& b){
                if(a.group->order!=b.group->order)return a.group->order<b.group->order;
                if(a.old!=b.old)return b.old;
                return std::lexicographical_compare(a.title.begin(),a.title.end(),b.title.begin(),b.title.end(),[&](char x,char y){return place(x)<place(y);});});
            headed=headed||std::any_of(rows.begin(),rows.end(),[&](const Row& row){return row.group->heading!=rows.front().group->heading;});
            std::vector<assets::ChallengeMapModel::Item> out;const missions::MapCategory* group=nullptr;
            for(auto& row:rows){
                if(headed&&(!group||group->heading!=row.group->heading))out.push_back(heading(row.group->heading));
                group=row.group;out.push_back(std::move(row.item));}
            return out;};
        for(const auto& filter:catalog_.map_filters){
            if(filter.source.empty()){for(auto& tab:model.listings)if(!tab.items.empty())tab.items.push_back(heading(filter.label));continue;}
            std::vector<Row> rows,done_rows;
            assets::ChallengeMapModel::Item category;category.text=text(filter.label);category.helper=text(filter.helper);
            assets::ChallengeMapModel::Item done_category=category; // map_listing completed predicate: the career's completed challenges
            for(const auto& m:catalog_.missions){
                if(!content_browser_&&!career_available(m.id))continue;
                if((!m.start&&!anywhere(m))||m.title.empty()||m.id=="ots_ind_01")continue; // Anywhere photos: no location, started in place
                const auto match=missions::evaluate_map_filter(m,filter);
                if(!match.error.empty())throw std::runtime_error("Original map filter "+filter.id+" failed: "+match.error);
                if(!match.value.value_or(false))continue;
                // No helper text: TU3's HasHelper (826485A0) is true only for map_filter / map_listing rows (the category above).
                assets::ChallengeMapModel::Item row;row.mission_id=m.id;row.text=text(m.title);
                row.description=text(described(m,teammates));
                const bool reachable=anywhere(m)||m.start_district()==active_district_||!district_map(m.start_district()).empty(),spot=m.challenge_type==9;
                row.can_sign_up=reachable&&entries_.startable(m);row.can_travel=reachable&&!anywhere(m)&&!spot;if(spot)row.sign_up_label="ID_CIC_PLAY_OTS";
                for(const auto& line:goal_rows(m,false))row.objectives.push_back(text(line));
                // ==== career story ==== the Kill It list, the standing and the row's icon (menu_picker SetIconState: owned / killed)
                for(const auto& line:goal_rows(m,true))row.killed_objectives.push_back(text(line));
                row.killable=killable(m);row.owned=!content_browser_&&career_completed(m.id);row.killed=!content_browser_&&career_killed(m.id);
                const bool fresh=career_fresh(m.id);
                if(row.killed)row.icon="killed";else if(row.owned)row.icon="owned";else if(fresh)row.icon="new"; // TU3 0x826481B8
                if(retail_career_&&retail_career_->reward_preview&&!content_browser_){const auto reward=retail_career_->reward_preview(m.id);row.rewards_shown=true;row.owned_reward=reward[0];row.killed_reward=reward[1];}
                put_on_map(row,m.world.empty()?m.start_district():m.world,m.map_icon,m.map_category.heading,m.start?&*m.start:nullptr);
                (!content_browser_&&career_completed(m.id)?done_rows:rows).push_back({&m.map_category,!fresh,m.title,std::move(row)});
            }
            category.children=listed(std::move(rows),filter.headed[0]);done_category.children=listed(std::move(done_rows),filter.headed[1]);
            if(!category.children.empty())model.listings[0].items.push_back(std::move(category));
            if(!done_category.children.empty())model.listings[1].items.push_back(std::move(done_category));
        }
        const auto lower=[](std::string v){for(auto& c:v)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return v;};
        for(const auto& d:catalog_.map_districts){ // retail listing order; destinations in another district need cross-district travel (not wired for locations yet)
            assets::ChallengeMapModel::Item district;district.text=text(d.title);district.helper=text(d.helper);std::vector<Row> rows;
            // A location row has no helper text (HasHelper 826485A0: map_filter / map_listing only); its description and photo
            // show in the details panel (CIC, ChallengeMapScreen::location_image).
            for(const auto& location:d.locations){if(!unlocked(location.unlock_category,location.unlock))continue;
                assets::ChallengeMapModel::Item row;row.mission_id=location.id;row.text=text(location.title);row.description=text(location.description);
                const auto world=location_world(d,location);row.can_travel=!world.empty()&&(iequals(world,active_district_)||!district_map(world).empty());
                put_on_map(row,location.id.starts_with("park:")?location.id.substr(5):d.world,"teleport",location.category.heading,&location.transform); // fe_locations.Icon's default
                rows.push_back({&location.category,true,location.title,std::move(row)});}
            district.children=listed(std::move(rows),false);
            if(!district.children.empty())model.listings[2].items.push_back(std::move(district));
        }
        // Original map_listing progression_active/completed predicates reject
        // NoProfileFreeSkate and ProfileFreeSkate. Completed also needs genuine
        // completed challenges. Content inspection deliberately shows all data.
        if(!content_browser_){
            if(freeplay_){model.super_categories.erase(model.super_categories.begin(),model.super_categories.begin()+2);model.listings.erase(model.listings.begin(),model.listings.begin()+2);}
            else if(std::none_of(catalog_.missions.begin(),catalog_.missions.end(),[&](const auto& m){return career_completed(m.id);})){model.super_categories.erase(model.super_categories.begin()+1);model.listings.erase(model.listings.begin()+1);}
        }
        model.items=model.listings[0].items;model.selected=0;model.sub_listing=false;model.teleport_request.clear();model.signup_request=false;model.replay=-1;model.stuff_title.clear();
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
        runtime_.reset();entries_.leave();initial_=m;reset();const auto& s=m->arrival?*m->arrival:*m->start;teleport_matrix_=s; // "Go there": the challenge's MapStartLocation / Location
        std::cout<<"MISSION_MAP teleport "<<m->id<<" (HOST locator reset; native travel pending)\n";return {s[12],s[13],s[14]};
    }
    // ==== missions ==== FrontEndState_EndChallengeOptions OptionSelect 825F13F8 Retry: run the challenge again from its
    // authored start (the accept edge in the viewer re-places the player and the leader). The career keeps its progress.
    bool restart(std::string_view id){
        const auto* m=catalog_.find(id);if(freeplay_||!m)return false;
        if(const auto* activity=graph_flow_?next_lot_activity(*m):nullptr){ // an Own the Lot: its next activity (see accept_selected)
            std::cout<<"MISSION_ENTRY Own the Lot "<<m->id<<" starts its activity "<<activity->id<<std::endl;m=activity;}
        entries_.leave();initial_=m;start_run(*m);
        std::cout<<"MISSION_ENTRY retry "<<m->id<<" (objective card: "<<(kill_it_replay_?"Kill It":"Own It")<<" group)"<<'\n';return true;}
    const std::string& last_completed_id()const{return last_completed_id_;}
    bool last_completed_killed_it()const{return last_completed_killed_it_;}
    // ==== career chain ==== Quit Challenge: global/abandonchallenge (objectives_shared aa5b0744 / tutorials 5371e93a) plays
    // AudioPlayerQuitChallenge and goes to `complete` without a pass, so the career does not advance and no end screen opens.
    bool quit(){
        if(!runtime_)return false;
        const auto& m=runtime_->mission();
        std::cout<<"MISSION_QUIT "<<m.id<<" (global/abandonchallenge; quit speech "<<(m.audio_player_quit.empty()?std::string("-"):m.audio_player_quit)<<" not played)"<<std::endl;
        leave_challenge();return true;}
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
    // A on the poster fades the screen to black first (825ED410); the game then calls accept_selected (825EE188). Off: A accepts at once (the checks).
    bool poster_fades=false;
    bool poster_accepted()const{return poster_accepted_&&modal();}
    // The open sign-up poster's challenge starts (behind the A press's black; also a world-switch arrival).
    bool accept_selected(){
        if(!modal()||!entries_.selected())return false;
        poster_accepted_=false;
        // ==== career story ==== an Own the Lot starts one of its games (its own graph is empty): the one picked from its list; HOST: the next
        // one to do when nobody was asked (the headless checks).
        const auto* chosen=entries_.selected();
        if(const auto* activity=lot_game_?lot_game_:graph_flow_?next_lot_activity(*chosen):nullptr){
            std::cout<<"MISSION_ENTRY Own the Lot "<<chosen->id<<" starts its activity "<<activity->id<<std::endl;chosen=activity;}
        start_run(*chosen);entries_.accept();
        std::cout<<"MISSION_ENTRY accept "<<definition().id<<" (objective card: "<<(kill_it_replay_?"Kill It":"Own It")<<" group)"<<std::endl;return true;}
    void map_signup(std::string_view id,int replay=-1){if(freeplay_||!open_poster(id))throw std::runtime_error("Map challenge has no source-backed signup in this mode");plan_replay(replay);std::cout<<"MISSION_ENTRY map confirmation "<<id<<'\n';}
    bool modal()const{return entries_.state()==missions::EntryController::State::confirmation;}
    // The player signs up here (D-pad up, 82D52D68): the poster opens. An Own the Spot has none, it starts at once (82D5354C).
    bool select_signup(std::string_view id){
        if(!open_poster(id))return false;
        std::cout<<"MISSION_ENTRY confirmation "<<definition().id<<'\n';
        if(definition().challenge_type==9)accept_selected();
        return true;}
    // D-pad up where several challenges have their sign-up (once): the player is asked which (826660F0).
    bool take_signup_choice(){return std::exchange(signup_choice_,false);}
    // IsAllowedToSignup 82D53058: not in a bail (82568FA8), nor while someone chases the player (825616B0). The prompt says "Please Wait".
    void set_signup_allowed(bool on){signup_allowed_=on;}
    // The pause menu's Challenge Objectives page: the running challenge's goals and which are done (825BF358: the displayed objectives of
    // the Owned and the Killed group), how far the career has it, and both tiers' board sales.
    assets::MissionEntryModel objectives_page()const{
        assets::MissionEntryModel model;if(!runtime_)return model;
        const auto& m=runtime_->mission();model.title=m.title;
        const auto list=[&](std::size_t group,std::vector<std::string>& rows,std::vector<bool>& done){
            const auto& goals=runtime_->group_objectives(group);
            for(const auto place:runtime_->shown_goals(group,goals.size())){
                rows.push_back(goal_text(m,m.objectives[goals[place]],runtime_->group_text(group,place)));
                done.push_back(runtime_->group_status(group,place)==missions::ObjectiveStatus::complete);}};
        list(0,model.objectives,model.done);
        model.killable=!m.killed_it_groups.empty();if(model.killable)list(1,model.killed_objectives,model.killed_done);
        model.killed=career_killed(m.id);model.owned=career_completed(m.id)&&!model.killed;model.kill_replay=replay_==1;
        if(retail_career_&&retail_career_->reward_preview&&!content_browser_){const auto reward=retail_career_->reward_preview(m.id);model.owned_reward=reward[0];model.killed_reward=reward[1];}
        return model;
    }
    // The challenges whose sign-up the player stands at (none while one runs or a poster is up).
    std::vector<const missions::Mission*> nearby_signups()const{return runtime_||modal()?std::vector<const missions::Mission*>{}:entries_.nearby();}
    // The game put the skater back at his start. With the retail graph that is no event of the challenge: the graph has its goals reset
    // when it restarts.
    void reset(){
        last_tick_=(std::numeric_limits<std::uint64_t>::max)();
        if(runtime_&&retail_graph_)return;
        if(runtime_)runtime_->reset();
        new_attempt();requests_.clear();testers_.clear();
    }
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
        if(modal()){ // 825ED410: A in an Own the Lot's list brings the game's own poster, B there the list again
            if(poster_accepted_)return true;
            const auto* game=lot_choice();
            if(decline&&lot_game_){lot_game_=nullptr;lot_row=1;}
            else if(accept&&!decline&&game){lot_game_=game;std::cout<<"MISSION_ENTRY Own the Lot "<<definition().id<<" shows "<<game->id<<'\n';}
            else if(decline){std::cout<<"MISSION_ENTRY decline "<<definition().id<<'\n';entries_.decline();next_replay_.reset();}
            else if(accept){if(poster_fades)poster_accepted_=true;else accept_selected();}
            return true;
        }
        if(open)if(const auto here=nearby_signups();!here.empty()&&signup_allowed_){ // (none over a running challenge)
            if(here.size()>1)signup_choice_=true;else select_signup(here.front()->id);
            return true;}
        if(open&&park_teleport_nearby_){teleport_matrix_=park_teleports_[*park_teleport_nearby_].end;park_teleport_taken_=true;std::cout<<"TELEPORT park slot "<<*park_teleport_nearby_<<'\n';return true;}
        if(open&&teleport_nearby_){teleport_request_=teleport_nearby_->id;std::cout<<"TELEPORT sign-up "<<teleport_request_<<" -> "<<teleport_nearby_->teleport->world<<" "<<teleport_nearby_->teleport->locator<<" (asks first)\n";return true;}
        return false;
    }
    // ==== worlds ==== the walk-in teleport the player signed up for (once), and its exit.
    std::string take_teleport_request(){return std::exchange(teleport_request_,{});}
    const missions::Mission::TeleportExit* teleport_exit(std::string_view id)const{const auto* m=catalog_.find(id);return m&&m->teleport?&*m->teleport:nullptr;}
    // The locator of the last teleport_to (once): a Challenge Map destination travels as TeleportLocalToWorldLocation(onboard 0).
    std::optional<std::array<float,16>> take_teleport_matrix(){return std::exchange(teleport_matrix_,std::nullopt);}
    void fill(assets::MissionEntryModel& model,const std::vector<std::string>& teammates={})const{
        model={};if(freeplay_)return;
        const auto* selected=entries_.selected();
        using Prompt=assets::MissionEntryModel::Prompt;
        if(!selected&&park_teleport_nearby_){model.view=assets::MissionEntryModel::View::nearby;model.prompt=Prompt::teleport;model.title="ID_COMMON_TELEPORT";return;}
        if(runtime_)return;
        if(!selected&&teleport_nearby_){model.view=assets::MissionEntryModel::View::nearby;model.prompt=Prompt::teleport;model.title=teleport_nearby_->title;model.family=teleport_nearby_->family;return;} // the SignUpHUD's teleport prompt
        if(!selected)return;
        model.view=modal()?assets::MissionEntryModel::View::confirmation:assets::MissionEntryModel::View::nearby;
        if(modal()&&lot_game_)selected=lot_game_;
        model.title=selected->title;model.description=described(*selected,teammates);model.family=selected->family;model.can_accept=!selected->objectives.empty()||retail_career_.has_value();
        if(!modal()){
            if(entries_.nearby().size()>1)model.title="ID_SIGNUP_MULTIPLIESIGNUP_SIGNUPHUD"; // "Multiple Challenges" (82665DA0)
            else if(selected->challenge_type==9)model.prompt=Prompt::own_the_spot;
            if(!signup_allowed_)model.prompt=Prompt::wait;
            return;}
        if(!lot_game_)if(const auto rows=lot_rows(*selected);!rows.empty()){ // ==== career story ==== an Own the Lot: the list of its games
            static constexpr std::array kinds{"ID_CHALLENGE_TYPE_ACCUMULATION","ID_CHALLENGE_TYPE_GAP","ID_CHALLENGE_TYPE_TAG","ID_OTL_OFFLINE_SIMULPLAY",
                                              "ID_CHALLENGE_TYPE_SURVIVAL","ID_CHALLENGE_TYPE_GROUPTRICKLIST"}; // 8302CAB8, their names offline
            for(std::size_t i=0;i<rows.size();++i)
                if(rows[i])model.lot_games.emplace_back("#"+rows[i]->title,career_completed(rows[i]->id)?1:0);
                else model.lot_games.emplace_back(kinds[rows[i+1]->lot_activity_kind],2);
            return;}
        // ==== career story ==== (user play 2026-11-15: "Killed Its don't exist") both lists, as the game's poster shows them:
        // the Own it rows and, for a killable challenge, the Kill it rows; the movie picks what to show from the standing.
        model.objectives=goal_rows(*selected,false);
        model.killed_objectives=goal_rows(*selected,true);
        model.killable=killable(*selected);model.owned=career_completed(selected->id);model.killed=career_killed(selected->id);
        if(retail_career_&&retail_career_->reward_preview&&!content_browser_){ // the reward lines (InitRewards): the career's board sales
            const auto reward=retail_career_->reward_preview(selected->id);model.rewards_shown=true;model.owned_reward=reward[0];model.killed_reward=reward[1];}
    }
    // ==== career story ==== called at the top of the first step after an accept (before any objective is evaluated): the
    // ChallengeBridge starts the challenge's retail state graph there, so the host's own flow never runs a tick of it.
    void set_accept_hook(std::function<void()> hook){accept_hook_=std::move(hook);accept_hook_seen_=accepts_;}
    void step(missions::Point point,std::uint64_t tick,const GameplayTelemetry* telemetry=nullptr){
        if(freeplay_)return;
        if(accept_hook_&&accept_hook_seen_!=accepts_){accept_hook_seen_=accepts_;accept_hook_();}
        if(tick==last_tick_)return;last_tick_=tick;
        last_point_=point;last_body_=telemetry&&telemetry->body?*telemetry->body:missions::Body{point};
        // ==== career story ==== Own the Spot discovery (0x8255BD38): with discovery allowed and no challenge running, the first
        // time the player is inside a spot's OTSTriggerBoundary the spot is discovered (its sign-up and map row appear)
        if(retail_career_&&retail_career_->discover&&retail_career_->discovery_allowed&&!runtime_&&!freeplay_&&retail_career_->discovery_allowed())
            for(const auto& m:catalog_.missions)if(m.spot_trigger_volume_id&&iequals(m.district,active_district_)&&!retail_career_->discovered(m.id))
                for(const auto& v:m.volumes)if(v.id==*m.spot_trigger_volume_id&&v.supported&&v.overlaps(last_body_)){retail_career_->discover(m.id);break;}
        entries_.update(point);
        if(photographer_&&!photographer_option())photographer_.reset(); // the challenge ended
        const auto* was=teleport_nearby_;teleport_nearby_=nullptr;
        if(!runtime_&&!modal())for(const auto& m:catalog_.missions){
            if(!m.teleport||!iequals(m.district,active_district_)||!(content_browser_||career_available(m.id)))continue;
            for(const auto& v:m.volumes)if(v.id==m.teleport->volume&&v.supported&&v.overlaps(last_body_))teleport_nearby_=&m;
        }
        if(teleport_nearby_!=was&&teleport_nearby_)std::cout<<"TELEPORT nearby "<<teleport_nearby_->id<<" ("<<teleport_nearby_->title<<")\n";
        const auto park_was=park_teleport_nearby_;park_teleport_nearby_.reset();
        if(!modal())for(std::size_t i=0;i<park_teleports_.size()&&!park_teleport_nearby_;++i){ // inside the oriented 2 x 2 x 2 box (free skate too)
            const auto& s=park_teleports_[i].start;const float d[3]{point[0]-s[12],point[1]-s[13],point[2]-s[14]};bool inside=true;
            for(int a=0;a<3;++a)inside=inside&&std::fabs(d[0]*s[4*a]+d[1]*s[4*a+1]+d[2]*s[4*a+2])<=2.f;
            if(inside)park_teleport_nearby_=i;}
        if(park_teleport_nearby_&&park_teleport_nearby_!=park_was)std::cout<<"TELEPORT park nearby slot "<<*park_teleport_nearby_<<'\n';
        if(runtime_){
            evaluate_objectives(telemetry);
            if(retail_graph_){ // ==== career story ==== the retail state graph takes the objective events and decides the outcome
                for(auto& r:runtime_->take_requests())requests_.push_back(std::move(r));
                const auto next=status();if(next!=last_log_){std::cout<<next<<'\n';last_log_=next;}
                return;
            }
            take_presentation();
            if(!runtime_){const auto next=status();if(next!=last_log_){std::cout<<next<<'\n';last_log_=next;}return;} // the challenge failed this tick
            director_.update(1.f/60.f);
            check_completion();
            if(runtime_&&follow_remaining_){ // one 60 Hz objective tick of the remaining timer
                *follow_remaining_-=1.f/60.f;
                if(*follow_remaining_<=0.f)fail_follow("FollowTheLeaderRemainingTimer expired: eChallengeFlow.Lose");
            }
            // Out of range (PROVISIONAL, user playtest 2026-11-03: retail fails a follower beyond FTLMaxFollowDistance).
            // No native loss path is recovered yet. A bail must not fail on its own (user report), so the check pauses
            // while the player wipes out and recovers, and needs 1 s continuously out of range.
            if(wiping_)out_of_range_seconds_=0.f;
            else if(runtime_&&!has_failure_objectives()&&!follow_remaining_&&!leader_end_volume_reached_&&runtime_->mission().follow_max_distance_meters&&
                    leader_distance_&&*leader_distance_>*runtime_->mission().follow_max_distance_meters){
                out_of_range_seconds_+=1.f/60.f;
                if(out_of_range_seconds_>=1.f){out_of_range_seconds_=0.f;fail_follow("PROVISIONAL leader beyond FTLMaxFollowDistance for 1 s (not wiping out)");}
            }else out_of_range_seconds_=0.f;
        }
        const auto next=status();if(next!=last_log_){std::cout<<next<<'\n';last_log_=next;}
    }
    // One evaluation of the goals' scripts, with this tick's telemetry.
    void evaluate_objectives(const GameplayTelemetry* telemetry){
        missions::Frame frame;frame.position=last_point_;frame.body=last_body_;
        frame.distance_to_leader=leader_distance_;frame.distance_to_nearest_ai_skater=nearest_ai_distance_;
        frame.used_session_marker=std::exchange(marker_used_,false);
        frame.set_session_marker=std::exchange(marker_set_,false);
        if(frame.used_session_marker.value_or(false))graph_feed_.use_marker=true;
        if(frame.set_session_marker.value_or(false))graph_feed_.set_marker=true;
        frame.host=[this](std::string_view api,const std::vector<missions::NativeValue>& args){return native(api,args);};
        const bool fresh=telemetry&&!(telemetry_&&telemetry_->tick==telemetry->tick);
        if(telemetry)telemetry_=*telemetry;
        if(telemetry_){
            if(!fresh){ // no new scoring tick (the park editor, a held simulation): the skater as he was, and nothing happens
                telemetry_->events={};
                if(telemetry_->bail&&!telemetry_->bail->scoring)telemetry_->bail.reset();}
            feed_graph(*telemetry_);
            fill_frame(*telemetry_,frame);
        }
        if(evaluation_||retail_graph_)try{results_=runtime_->update(frame);error_.clear();}catch(const std::exception& e){error_=e.what();}
    }
    // ==== career story ==== the scoring events the retail state graphs listen to (sequencebegin, sequencecomplete, aircompleted,
    // grindcompleted, wipeoutover): taken by the ChallengeBridge once per challenge tick.
    void feed_graph(const GameplayTelemetry& t){
        const auto& e=t.events;auto& feed=graph_feed_;
        const bool was_in_sequence=std::exchange(sequence_active_,t.in_sequence);
        if(t.in_sequence&&!was_in_sequence)feed.sequence_begin=true;
        if(e.sequence_ended){feed.sequence_complete=true;feed.sequence_wiped=e.sequence_wiped;feed.sequence_marker=e.sequence_marker;feed.sequence_score=e.sequence_points;
            feed.sequence_tricks=e.sequence_tricks;feed.sequence_types=e.sequence_types;feed.sequence_grind=e.sequence_grind;}
        if(t.in_air&&!feed_in_air_)flown_over_.clear();
        feed_in_air_=t.in_air;
        if(e.air_finished){feed.air_completed=true;feed.air_wiped=e.air_wiped;feed.air_height=e.air_height;feed.air_distance=e.air_distance;}
        if(e.grind_length){feed.grind_completed=true;feed.grind_length=*e.grind_length;}
        if(t.bail&&!t.bail->scoring){feed.wipeout_over=true;feed.bail_score=t.bail->score;}
        wiping_=t.wiping_out;
    }
    // The tick for the objectives: its events, and the natives they ask by name (research/OBJECTIVE_ENGINE.md).
    void fill_frame(const GameplayTelemetry& t,missions::Frame& frame){
        const auto& e=t.events;const bool landed=e.air_finished&&!e.air_wiped;
        frame.in_sequence=t.in_sequence;frame.sequence_completed=e.sequence_completed;frame.sequence_score=e.sequence_points;
        frame.points_awarded=e.points_awarded;frame.tricks=e.tricks;
        frame.wiping_out=t.wiping_out;frame.bailing=t.bail&&t.bail->scoring;frame.bail_score=t.bail?t.bail->score:0.f;
        frame.went_off_board=e.went_off_board;frame.pushes=e.pushes;frame.pump=e.pump;
        if(t.in_air)for(const auto* list:{&view_.props,&view_.park_objects})for(const auto& p:*list)if(p.under_player&&p.type>=0)flown_over_.insert({p.type,2}); // AirOver
        if(landed)frame.air=missions::Frame::Air{e.air_height,e.air_spin_degrees,e.air_body_flips,flown_over_};
        if(view_.grind_guids)grind_splines_.assign(view_.grind_guids->begin(),view_.grind_guids->end());
        if(e.grind_length)frame.grind=missions::Frame::Grind{*e.grind_length,grind_splines_};
        const auto value=[&](const char* key,double v){frame.values[key]=v;};
        const auto flag=[&](const char* key,bool v){frame.values[key]=v?1.0:0.0;frame.booleans.insert(key);};
        flag("Grind.IsGrinding",t.grinding);flag("Gesture.IsGesturing",t.gesturing);flag("Wipeout.IsWipeoutOver",t.wipeout_over);flag("ObjectiveGameInfo.IsOnlineGame",false);
        flag("Stance.IsFakie",t.riding_fakie);flag("Stance.IsSwitch",t.riding_switch);flag("Stance.IsRegular",t.regular_stance);flag("Stance.IsGoofy",!t.regular_stance);
        flag("Manual.IsManualing",t.manualing);flag("Manual.IsNoseManualing",t.manualing&&t.nose_manual);flag("Manual.IsTailManualing",t.manualing&&!t.nose_manual);
        value("Manual.ManualDistance",t.manual_length);value("Manual.ManualTime",t.manual_time);
        value("Manual.NoseManualTime",t.nose_manual?t.manual_time:0.f);value("Manual.TailManualTime",t.nose_manual?0.f:t.manual_time);
        flag("ObjectiveAir.AirCompleted",landed);value("ObjectiveAir.GetCurrentDegreesOfSpin",t.current_spin_degrees);
        value("ObjectiveAir.GetTimeToGrind",t.time_to_grind.value_or((std::numeric_limits<float>::max)()));
        flag("ObjectiveLocomotion.IsOffBoard",t.off_board);flag("ObjectiveLocomotion.IsOnBoard",!t.off_board);
        flag("ObjectiveLocomotion.IsOnGround",t.on_ground);flag("ObjectiveLocomotion.IsInAir",t.in_air);
        value("ObjectiveLocomotion.GetSpeed",t.speed);flag("ObjectiveLocomotion.IsLastPumpUserControlled",t.last_pump_by_player);
        frame.memberships["Tricks.BeganTrick"]=e.begun_tricks;frame.memberships["Tricks.BeganTrickGroup"]=e.begun_trick_groups;
    }
    // Objective completion: an owned objective whose original predicate returns true is complete (latched, as a
    // cChallengeObjective leaves Active); the challenge completes when every owned objective is complete and its
    // points requirement is met (PointRequirement 0 for these). INFERRED from the S2 objective-group flow; the S3
    // challenge state graph / message handlers that also run on completion are not ported.
    void fail_challenge(std::string_view reason,const std::string& message){
        if(!runtime_)return;
        const auto& m=runtime_->mission();last_failed_id_=m.id;failed_message_=message.empty()?m.central_failed:message;failed_audio_hook_=m.audio_player_failed;++failures_;
        std::cout<<"MISSION_FAILED "<<m.id<<" ("<<reason<<")"<<std::endl;
        leave_challenge();}
    // Nothing of the last attempt stays: its presentation, its result, what the graph has not been told yet.
    void new_attempt(){
        dropper_filter_=0;dropper_enabled_.reset();dropper_ui_=dropper_cursor_=true;
        endpoint_event_=result_in_=leader_end_volume_reached_=false;event_icons_.clear();minimap_=true;follow_remaining_.reset();owned_pending_tick_.reset();
        director_.clear();callout_.reset();results_.clear();latched_.clear();error_.clear();
        graph_feed_={};wiping_=sequence_active_=false;flown_over_.clear();grind_splines_.clear();
    }
    void leave_challenge(){runtime_.reset();entries_.leave();new_attempt();}
    void plan_replay(int type){next_replay_=type<0?std::nullopt:std::optional<int>(type);}
    // The run of a challenge starts: its goals from the beginning, on the Kill It card when it is a replay.
    void start_run(const missions::Mission& m){
        restarted_=retail_graph_&&runtime_&&runtime_->mission().id==m.id;
        new_attempt();requests_.clear();testers_.clear();
        if(!restarted_)runtime_=std::make_unique<missions::ObjectiveRuntime>(m); // (a restart: the graph resets its goals)
        if(!restarted_)replay_=next_replay_;
        next_replay_.reset();
        kill_it_replay_=(replay_?*replay_==1:career_completed(m.id))&&!m.killed_it_groups.empty();card_group_.reset();graph_card_=false;
        ++accepts_;completed_title_.clear();last_tick_=(std::numeric_limits<std::uint64_t>::max)();
        career_started(m.id);
    }
    // A running challenge that authors retail FailureObjectives (the FTL distance handlers: PCU Tour >= 100 m, Shingo >= 50 m).
    bool has_failure_objectives()const{
        if(!runtime_)return false;const auto& m=runtime_->mission();
        for(auto i:m.owned_objectives)if(i<m.objectives.size()&&!m.objectives[i].failures.empty())return true;return false;}
    void fail_follow(std::string_view reason){fail_challenge(reason,{});}
    // ==== career chain ==== without the retail graph: what the objectives asked for and did since the last tick.
    void take_presentation(){
        if(!runtime_)return;
        for(auto& r:runtime_->take_requests())requests_.push_back(std::move(r));
        for(auto& e:runtime_->take_events()){
            using Kind=missions::RuntimeEvent::Kind;const auto place=static_cast<std::size_t>(e.index);
            if(e.kind==Kind::failed&&runtime_->mission().family=="tutorial"){ // tutorials e4473d6f: Objectives.ResetObjective(group, ObjectiveIndex, true, false)
                runtime_->reset_objective(0,place,true,false);
                std::cout<<"MISSION_OBJECTIVE failed "<<runtime_->mission().id<<" "<<e.objective<<" ("<<e.source<<"): reset (tutorials objectivefailed)"<<std::endl;
            }else if(e.kind==Kind::failed){
                // objectives_shared 94c965c0: FailAllObjectiveStatus, the failure HAL text as a modified central message (the challenge's
                // CentralMessageHALIDChallengeFailed when the handler has none), the result selector, cleanup.
                fail_challenge("objectivefailed: "+e.objective+" "+e.source+" (leader "+(leader_distance_?std::to_string(*leader_distance_):std::string("-"))
                               +" m, nearest AI "+(nearest_ai_distance_?std::to_string(*nearest_ai_distance_):std::string("-"))+" m)",
                               runtime_->failure_text(0,place,static_cast<std::size_t>(e.failed_index)));
                return;
            }else if(e.kind==Kind::not_enough_points)runtime_->reset_group(0); // objectives_shared didnotgetenoughpoints
            else if(e.kind==Kind::presentation)start_presentation(e.objective+" "+e.source,std::move(e.events));
        }
    }
    // What an event of the running presentation group does (research/PRESENTATION_DIRECTOR.md), and what the group then waits for.
    PresentationDirector::Wait present_event(const PresentationDirector::Group& group,const missions::PresentationEvent& ev){
        const auto told=[&](const std::string& what){std::cout<<what<<" ("<<group.name<<")\n";};
        const std::string& name=ev.arg1.empty()?ev.arg2:ev.arg1;
        switch(ev.type){
        case 2u:case 3u: // Speech (the group waits for the end of the line, 10 s at most), SpeechNoWait
            presentation_speech_.push_back({ev.arg1,std::atoi(ev.arg2.c_str())});
            if(speech_logged_.insert(ev.arg1+" "+ev.arg2).second)told("MISSION_SPEECH "+ev.arg1+" line "+ev.arg2);
            if(ev.type==3u)return {};
            return [this,left=10.f](float seconds)mutable{left-=seconds;return left<=0.f||(presentation_speech_.empty()&&!speaking_);};
        case 4u: // Wait
            return [left=static_cast<float>(std::atof(ev.arg1.c_str()))](float seconds)mutable{left-=seconds;return left<=0.f;};
        case 20u: // Show / HideTutorialCalloutHUD (hud2/hudtutorial)
            callout_picture_=ev.arg1;callout_=ev.arg2;told("MISSION_CALLOUT show "+*callout_+(callout_picture_.empty()?"":" with "+callout_picture_));return {};
        case 15u:case 16u:minimap_=ev.type==15u;told(std::string("MISSION_MINIMAP ")+(minimap_?"shown":"hidden"));return {};
        case 21u:
            if(callout_)told("MISSION_CALLOUT hide");
            callout_.reset();return {};
        // ==== career story ==== the object dropper's commands (diy-park-report.md): 55 ClearObjectDropperInputFilters, 56 AddAll...,
        // 57 RemoveObjectDropperInputFilter(name) work on E+536 (main.cpp applies dropper_filter() to the editor); 53 / 54 Show / Hide
        // ObjectDropperUI, 60 / 61 Disable / EnableObjectDropper, 69 HideObjectDropperCursor.
        case 53u:case 54u:dropper_ui_=ev.type==53u;told(std::string("MISSION_DROPPER UI ")+(dropper_ui_?"shown":"hidden"));return {};
        case 55u:dropper_filter_=0;told("MISSION_DROPPER filters cleared");return {};
        case 56u: // (82578A80 takes General_Pan and General_Elevate out again)
            dropper_filter_=~0ull;
            for(const char* action:{"General_Pan","General_Elevate"})dropper_filter_&=~(1ull<<editor_action_bit(action));
            told("MISSION_DROPPER every input but the camera's filtered");return {};
        case 57u:
            if(const int bit=editor_action_bit(name);bit>=0){dropper_filter_&=~(1ull<<bit);told("MISSION_DROPPER "+name+" allowed");}
            else told("MISSION_DROPPER unknown filter "+name);
            return {};
        case 60u:case 61u:dropper_enabled_=ev.type==61u;told(std::string("MISSION_DROPPER ")+(*dropper_enabled_?"enabled":"disabled"));return {};
        case 69u:dropper_cursor_=false;told("MISSION_DROPPER cursor hidden");return {};
        // ==== career story ==== Add / RemoveIcon: a round minimap icon (arg1 its record, e.g. race_final; arg2 its place). A follow challenge
        // has its finish arrow up from its first objective's activation until that is complete (the user's retail clip, 2026-11-16).
        case 66u:case 67u:endpoint_event_=ev.type==66u;if(endpoint_event_)event_icons_[ev.arg2]=ev.arg1;else event_icons_.erase(ev.arg2);told(std::string("MISSION_ENDPOINT ")+(endpoint_event_?"shown ":"removed ")+ev.arg1+' '+ev.arg2);return {};
        default:break;
        }
        if(event_player_)if(auto wait=event_player_(ev))return std::move(*wait);
        told("MISSION_PRESENTATION event "+std::to_string(ev.type)+' '+ev.arg1+' '+ev.arg2+" not run");
        return {};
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
    void set_card_group(std::size_t group){card_group_=group;}
    std::size_t card_group()const{return card_group_.value_or(kill_it_replay_?1:0);}
    bool retail_graph()const{return retail_graph_;}
    missions::ObjectiveRuntime* objective_runtime(){return runtime_.get();}
    // The presentation groups: an objective's (its activation, completion, failure or a hint's), the graph's own. The graph's bridge gives
    // the time and may take them all back.
    void set_event_player(std::function<std::optional<PresentationDirector::Wait>(const missions::PresentationEvent&)> player){event_player_=std::move(player);}
    void start_presentation(std::string name,std::vector<missions::PresentationEvent> events){if(!events.empty())director_.start({std::move(name),std::move(events)});}
    bool presenting(std::string_view name)const{return director_.has(name);}
    // ==== career story ==== the round minimap (research/CAREER_STORY.md section 62): whether the presentation events leave it on, and the icons
    // they put there; an icon record's picture at a place.
    bool minimap()const{return minimap_;}
    const std::map<std::string,std::string>& event_icons()const{return event_icons_;}
    void add_minimap_icon(std::vector<assets::MiniMapIcon>& out,const std::string& icon,float x,float z,const std::array<float,3>& colour={1.f,1.f,1.f})const{
        if(const auto i=catalog_.map_icons.find(icon);i!=catalog_.map_icons.end())out.push_back({i->second.picture,x,z,i->second.range>0.f?i->second.range:1000.f,colour});
    }
    // Between challenges: the sign-ups and teleports of this world (8254DF70), the spots that were found (8255BAB8).
    std::vector<assets::MiniMapIcon> minimap_icons()const{
        std::vector<assets::MiniMapIcon> out;
        if(freeplay_||runtime_)return out;
        const auto put=[&](const missions::Mission& m){if(m.start)add_minimap_icon(out,m.map_icon,(*m.start)[12],(*m.start)[14]);};
        for(const auto* m:entries_.signups()){
            const auto type=m->challenge_type;const auto tagged=[&](std::string_view tag){return std::find(m->map_tags.begin(),m->map_tags.end(),tag)!=m->map_tags.end();};
            if(type!=4&&type!=9&&type!=42&&type!=51&&(type!=32||tagged("Pro")||tagged("Map")))put(*m);
        }
        for(const auto& m:catalog_.missions)if(iequals(m.district,active_district_)&&(m.teleport?content_browser_||career_available(m.id):m.challenge_type==9&&retail_career_&&retail_career_->discovered&&retail_career_->discovered(m.id)))put(m);
        return out;
    }
    void update_presentation(float seconds){director_.update(seconds);}
    void clear_presentation(){director_.clear();callout_.reset();}
    // The goals' scripts while a presentation holds the simulation: nothing happens there, but the pad is read live.
    void evaluate_held(const GameplayTelemetry::Pad& pad){if(runtime_&&telemetry_){telemetry_->pad=pad;evaluate_objectives(nullptr);}}
    std::optional<float> leader_distance()const{return leader_distance_;}
    bool take_leader_arrival(){return std::exchange(leader_arrival_,false);}
    // The player's scoring events since the last call (see step()).
    struct GraphFeed{bool sequence_begin{},sequence_complete{},sequence_wiped{},sequence_marker{},air_completed{},air_wiped{},grind_completed{},wipeout_over{},use_marker{},set_marker{};
        float sequence_score{},sequence_grind{},grind_length{},air_height{},air_distance{},bail_score{};int sequence_tricks{};
        std::array<std::int8_t,14> sequence_types{};}; // per Trick.eTrickType
    GraphFeed take_graph_feed(){return std::exchange(graph_feed_,{});}
    void set_graph_distance_meter(bool visible){graph_distance_meter_=visible;} // HUD2.Show(group, DistanceMeter, on) of the retail graph
    void set_graph_card(bool visible){graph_card_=visible;}                     // ... and the ObjectiveHUD's
    bool wiping()const{return wiping_;}
    std::uint64_t objective_tick()const{return last_tick_;}
    // The graph's HUD timer (HUD2.StartTimer on a ChallengeTimer): what hud2/hudtimer shows.
    void set_graph_timer(std::optional<float> seconds){follow_remaining_=seconds;}
    // The result presentations (the central message / Owned It / Killed It edge the viewer shows, then the end screen): equal to
    // completions() on the host path; with the retail graph a win is PRESENTED when the graph shows its result and COMPLETED
    // (career, rewards) when the end screen's Continue reached the graph's `complete` state.
    std::uint64_t presented_wins()const{return presented_wins_;}
    missions::Point last_point()const{return last_point_;}
    const missions::Body& last_body()const{return last_body_;}
    // The graph lost (objectivefailed -> eChallengeFlow.Lose): the failure text; the challenge stays running, the graph shows
    // its results and waits for Retry / Quit.
    void graph_failed(const std::string& message){
        if(!runtime_)return;
        const auto& m=runtime_->mission();last_failed_id_=m.id;failed_message_=message.empty()?m.central_failed:message;failed_audio_hook_=m.audio_player_failed;++failures_;
        callout_.reset();result_in_=true;
        std::cout<<"MISSION_FAILED "<<m.id<<" [retail state graph]"<<std::endl;
    }
    // The graph won (HUD2.Show OwnedItHUD / KilledItHUD): the result presentation starts; the challenge stays running until
    // graph_completed.
    void graph_won(bool killed_it){
        if(!runtime_)return;
        const auto& m=runtime_->mission();
        callout_.reset();result_in_=true;
        completed_central_message_=m.central_complete;completed_audio_hook_=m.audio_player_succeed;
        last_completed_killed_it_=killed_it;last_completed_id_=m.id;++presented_wins_;
        std::cout<<"MISSION_RESULT "<<m.id<<(killed_it?" Killed It":" Owned It")<<" [retail state graph]"<<std::endl;
    }
    // Retry in the end dialog: the same run of the challenge from its start; the graph resets the objectives and moves everyone.
    void graph_retry(){
        if(!runtime_)return;
        const auto& m=runtime_->mission();
        const std::string id=m.id;
        // ==== career story ==== the objective card's group is picked again for the new attempt (objectives_shared make_objectives
        // bcdc99d4 stores the completion type, 8090c369 binds Owned group 1 when it is Abandoned, else Killed group 1; RECOVERED,
        // hud-objective-killit-report.md): a Retry after this session's Owned / Killed result targets the Kill It group. The graph
        // records the career result only at `complete` (Continue), so this attempt's win counts too (user play 2026-11-21: the
        // retry after Owning still listed "Trick Into the Bank").
        const bool won_before=career_completed(id)||(last_completed_id_==id&&presented_wins_>0);
        kill_it_replay_=(replay_?*replay_==1:won_before)&&!m.killed_it_groups.empty(); // (own it or kill it, as chosen on the map: every attempt)
        new_attempt();completed_title_.clear();
        std::cout<<"MISSION_ENTRY retry "<<id<<" [retail state graph] (objective card: "<<(kill_it_replay_?"Kill It":"Own It")<<" group)"<<std::endl;
    }
    // Challenge.CompleteChallenge(self, Owned / Killed) reached by the graph's `complete` state: the career advances and the
    // challenge ends (the result screens were the graph's).
    void graph_completed(bool killed_it){
        if(!runtime_)return;
        const auto& m=runtime_->mission();
        const std::string id=m.id,title=m.title;
        completed_central_message_=m.central_complete;
        completed_audio_hook_=m.audio_player_succeed;
        const bool advanced=career_complete(id,killed_it);
        if(advanced||(killed_it&&career_completed(id)))accepted_career_results_.push_back({id,killed_it?1u:0u});
        last_completed_killed_it_=killed_it;
        for(const auto& reward:career_.take_rewards())std::cout<<"CAREER_REWARD "<<reward<<" (Unlock.UnlockProgressionReward; the reward unlock is not ported)"<<std::endl;
        std::cout<<"MISSION_COMPLETE "<<id<<(killed_it?" Killed It":" Owned It")<<(advanced?" (career progression applied)":" (no career change: already completed or not admissible)")<<" [retail state graph]"<<std::endl;
        // The finish arrow (event 66 / the leader in FTLEndVolume) goes with the challenge (user, 2026-11-17: it stayed up after the end).
        completed_title_=title;last_completed_id_=id;++completions_;leave_challenge();
    }
    // Challenge.CompleteChallenge(self, Abandoned) / a terminated challenge: it ends without a pass (a loss answered with
    // Quit, the pause menu's Quit Challenge).
    void graph_abandoned(){
        if(!runtime_)return;
        std::cout<<"MISSION_ABANDONED "<<runtime_->mission().id<<" [retail state graph]"<<std::endl;
        leave_challenge();
    }
private:
    bool retail_graph_{},leader_arrival_{},graph_distance_meter_{},graph_card_{};
    GraphFeed graph_feed_;
    std::optional<RetailCareer> retail_career_;
    bool graph_flow_{};
    std::vector<std::string> graph_rows_;
    std::uint64_t dropper_filter_=0;std::optional<bool> dropper_enabled_;bool dropper_ui_=true,dropper_cursor_=true; // ==== career story ==== (present_event)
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
        const std::string id=m.id,title=m.title;
        completed_central_message_=m.central_complete;
        completed_audio_hook_=m.audio_player_succeed;
        const bool advanced=career_complete(id,killed_it);
        // A replay may upgrade the saved tier without repeating Observatory actions.
        if(advanced||(killed_it&&career_completed(id)))accepted_career_results_.push_back({id,killed_it?1u:0u});
        last_completed_killed_it_=killed_it;
        for(const auto& reward:career_.take_rewards())std::cout<<"CAREER_REWARD "<<reward<<" (Unlock.UnlockProgressionReward; the reward unlock is not ported)"<<std::endl;
        std::cout<<"MISSION_COMPLETE "<<id<<(killed_it?" Killed It":" Owned It")<<(advanced?" (career progression applied)":" (no career change: already completed or not admissible)")<<'\n';
        completed_title_=title;last_completed_id_=id;++completions_;++presented_wins_;leave_challenge();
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
        std::size_t blocked=0;std::string first;for(const auto& r:results_)if(!r.value&&!r.error.empty()&&owned(r.objective)){++blocked;if(first.empty())first=r.objective+": "+r.error;}
        const auto group=card_group();
        return "MISSION: "+definition().title+" | objectives "+std::to_string(runtime_->group_completed(group,false,false))+"/"+std::to_string(runtime_->group_objectives(group).size())
            +(blocked?" | missing gameplay APIs "+std::to_string(blocked)+" ("+first+")":"")+(error_.empty()?"":" | "+error_);
    }
    void draw(render::DebugDraw&)const{} // Original world-ribbon renderer not ported; no substitute marker art.
};
}
