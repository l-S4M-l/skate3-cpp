// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/runtime.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace skate3::missions;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
Mission synthetic(std::string source){Mission m;m.id="synthetic";m.district="DIST_Test";m.objectives.push_back({"objective","objective","",std::move(source),"synthetic"});return m;}
Frame known(){Frame f;f.in_sequence=f.sequence_completed=f.went_off_board=f.wiping_out=f.used_session_marker=false;return f;}
using Kind=RuntimeEvent::Kind;
std::vector<RuntimeEvent> only(std::vector<RuntimeEvent> events,Kind kind){std::erase_if(events,[&](const RuntimeEvent& e){return e.kind!=kind;});return events;}
}
int main(int argc, char** argv){try{
    {
        // Own the Spot (82C71E28 / 82C71E80): a line begun while the group is not judged never counts, nor does a bail or one point too
        // few; a line that ends as the next one runs on is two lines.
        Mission m=synthetic("return ObjectiveTrigger.EnteredVolume('7','DIST_Test|spot')");
        Volume spot;spot.id=7;spot.name="spot";spot.supported=true;spot.half={2,2,2};spot.axes={Point{1,0,0},Point{0,1,0},Point{0,0,1}};
        m.volumes.push_back(spot);
        m.objectives[0].trigger_activation_mode=5u;
        m.objectives[0].triggers=objective_trigger::sequence_complete;
        m.objectives[0].points_valid="return ObjectivePoints.IsSequenceNewlyCompletePoints()";
        m.owned_objectives={0};
        m.owned_point_requirement=1000;
        ObjectiveRuntime r(m);
        auto f=known();
        const auto rolls=[&]{f.in_sequence=true;f.sequence_completed=false;r.update(f);};
        const auto ends=[&](float score,bool runs_on=false){f.in_sequence=runs_on;f.sequence_completed=score>0;f.sequence_score=score;r.update(f);};
        r.set_group_evaluation(0,false);rolls();r.set_group_evaluation(0,true);rolls();
        require(r.status(0)==ObjectiveStatus::enabled,"a line begun while the spot was not judged went live");
        ends(5000);
        require(!r.group_complete()&&r.group_points(0)==0,"a line begun while the spot was not judged counted");
        rolls();require(r.status(0)==ObjectiveStatus::active,"a line did not make the objective live");
        ends(0);
        require(r.status(0)==ObjectiveStatus::enabled&&r.group_points(0)==0,"a bailed line stayed live");
        rolls();ends(999);
        require(!r.group_complete()&&only(r.take_group_events(0),Kind::not_enough_points).size()==1,"a line one point short was not refused");
        r.reset_group(0);
        f.position={50,0,0};rolls();ends(3000,true);
        f.position={};rolls();ends(1000);
        require(r.group_complete(),"the line right after another one did not own the spot");
    }
    {
        // Own the Spot's shape: Owned and Kill It list the same objective with different scores. A landed sequence's score counts for the
        // objective it completes; a group that lacks only the score says so, and its graph starts it again.
        Mission m=synthetic("return true");
        m.objectives[0].triggers=objective_trigger::sequence_complete;
        m.objectives[0].points_valid="return ObjectivePoints.IsSequenceNewlyCompletePoints()";
        m.owned_objectives={0};
        m.owned_point_requirement=1000;
        m.killed_it_groups={{{0},1500}};
        ObjectiveRuntime r(m);
        const auto land=[&](float score){auto f=known();f.in_sequence=true;r.update(f);f.in_sequence=false;f.sequence_completed=true;f.sequence_score=score;r.update(f);};
        require(r.group_size(0)==2&&r.group_objectives(0).size()==1,"a score requirement is an objective of its own, the last");
        land(900);
        require(r.status(0)==ObjectiveStatus::complete&&!r.group_complete()&&r.group_points(0)==900,"900 points completed an Owned group of 1000");
        require(only(r.take_group_events(0),Kind::not_enough_points).size()==1,"nothing said that the score is not enough");
        r.reset_group(0);r.reset_group(1);r.take_group_events(1);
        land(1200);
        require(r.group_complete()&&!r.killed_it_complete(),"1200 points did not complete Owned alone");
        require(only(r.take_group_events(0),Kind::all_complete).size()==1&&only(r.take_group_events(1),Kind::not_enough_points).size()==1,"the groups' messages are wrong");
        r.reset_group(1);
        require(r.group_points(1)==0,"the reset kept the score");
        land(1500);
        require(r.killed_it_complete(),"1500 points did not Kill It");
    }
    { // the engine's triggers: an objective's scripts run on its own events only, whatever happens in between
        auto m=synthetic("InitVars(vars,'runs',0); vars.runs=vars.runs+1; return vars.runs==2 and ObjectiveAir.GetAirHeight()>1");
        m.objectives[0].triggers=objective_trigger::air_complete;
        m.owned_objectives={0};
        ObjectiveRuntime r(m);auto f=known();
        for(int i=0;i<5;++i)require(!r.update(f)[0].value,"the script ran without its event");
        f.air=Frame::Air{0.5f,0,0,{}};r.update(f);
        require(r.status(0)==ObjectiveStatus::active,"a low first air completed it");
        f.air->height=2;r.update(f);
        require(r.group_complete(),"the second air did not complete it");
    }
    { // ActivationMode 5 (most of the story's goals): live from a sequence's first tick to its last, with the volumes the skater is in
      // then; it is judged on the landing and forgets a lost sequence.
        auto m=synthetic("return Tricks.DidSpecificTrickGroup('grinds') and ObjectiveTrigger.EnteredVolume('17','x')");
        m.objectives[0].trigger_activation_mode=5;
        m.objectives[0].triggers=objective_trigger::sequence_complete;
        m.owned_objectives={0};
        Volume v;v.id=17;v.supported=true;v.half={1,1,1};v.axes={Point{1,0,0},Point{0,1,0},Point{0,0,1}};m.volumes.push_back(v);
        const std::vector<Frame::Trick> grind{{"fifty_fifty",{"grinds"}}};
        ObjectiveRuntime r(m);auto f=known();
        const auto sequence=[&](bool grinds,bool lands){
            f=known();f.in_sequence=true;r.update(f);
            require(r.status(0)==ObjectiveStatus::active,"the sequence did not start the objective");
            if(grinds)f.tricks=grind;
            r.update(f);f=known();f.sequence_completed=lands;r.update(f);};
        f.tricks=grind;r.update(f);
        require(r.status(0)==ObjectiveStatus::enabled,"the objective is live without a sequence");
        sequence(false,true);
        require(!r.group_complete()&&r.status(0)==ObjectiveStatus::enabled,"a trick from before the sequence counted");
        sequence(true,false);
        require(r.status(0)==ObjectiveStatus::enabled,"a lost sequence counted");
        sequence(false,true);
        require(!r.group_complete(),"a lost sequence's trick counted for the next");
        sequence(true,true);
        require(r.group_complete(),"the grind did not count");
    }
    { // a master objective completes the whole group, itself last
        auto m=synthetic("return ObjectiveLocomotion.SequenceCompleted()");
        m.objectives[0].master=true;
        m.objectives.push_back({"other","other","","return false","synthetic"});
        m.objectives[1].completion_events={{20,"","ID_DONE"}};
        m.owned_objectives={0,1};
        ObjectiveRuntime r(m);auto f=known();r.update(f);
        require(!r.group_complete(),"the master completed at once");
        f.sequence_completed=true;r.update(f);
        const auto events=r.take_events();
        require(r.group_complete()&&events.size()==3&&events[0].kind==Kind::presentation&&events[0].source=="complete"&&events[1].kind==Kind::complete&&events[1].index==0&&
                events[2].kind==Kind::all_complete,"the master objective did not complete its group");
    }
    { // the goal card: four goals of a list, what is done leaves a second later and the next one moves up (Own the Lot's tricks: 6, 8)
        auto m=synthetic("return Wipeout.IsWipingOut()");
        for(const char* name:{"b","c","d","e","f"})m.objectives.push_back({name,name,"","return false","synthetic"});
        m.objectives[1].display_in_hud=false;
        m.owned_objectives={0,1,2,3,4,5};
        m.card_states=6;m.card_news=8;
        using Places=std::vector<std::size_t>;
        ObjectiveRuntime r(m);auto f=known();r.update(f);
        require(r.shown_goals(0,4)==Places{0,2,3,4}&&r.shown_goals(0,9)==Places{0,2,3,4,5},"the first four goals");
        for(int i=0;i<60;++i)r.update(f);
        const auto set_ups=r.card_set_ups(0);
        f.wiping_out=true;r.update(f);f.wiping_out=false;
        require(r.status(0)==ObjectiveStatus::complete&&r.shown_goals(0,4)==Places{0,2,3,4},"a goal that is done is not seen done");
        for(int i=0;i<59;++i)r.update(f);
        require(r.shown_goals(0,4)==Places{0,2,3,4}&&r.card_set_ups(0)==set_ups,"it left the card at once");
        r.update(f);
        require(r.shown_goals(0,4)==Places{2,3,4,5}&&r.card_set_ups(0)==set_ups+1,"the next goal did not move up");
        m.card_states=m.card_news=30;m.flow_type=1; // a film: the steps that are not due are not shown
        ObjectiveRuntime film(m);film.update(f);
        require(film.shown_goals(0,4)==Places{0},"a step that is not due is shown");
        m.card_states=m.card_news=14;m.card_live_beside_news=false; // a lesson: what was done is seen alone, then the next step
        m.objectives[1].display_in_hud.reset();
        ObjectiveRuntime lesson(m);
        for(int i=0;i<60;++i)lesson.update(f);
        f.wiping_out=true;lesson.update(f);f.wiping_out=false;
        require(lesson.shown_goals(0,4)==Places{0},"the step that is done is not shown alone");
        for(int i=0;i<60;++i)lesson.update(f);
        require(lesson.shown_goals(0,4)==Places{0,1},"the next step did not come up");
    }
    { // a film that counts different tricks of a group (film_dwtn_03, film_indu_03): the graph adds each to the list as a goal completes
        Mission m;m.id="film";m.district="DIST_Test";m.unique_trick_group="grinds";m.flow_type=1;
        for(const char* name:{"a","b"}){
            m.objectives.push_back({name,name,"","return ObjectiveInfo.NumUniqueTrickDone()>=ObjectiveInfo.GetTotalNumCompletedObjectives(false)+1","film"});
            m.objectives.back().triggers=objective_trigger::sequence_complete;}
        m.owned_objectives={0,1};
        ObjectiveRuntime r(m);
        const auto land=[&](const char* trick,const char* group){auto f=known();f.in_sequence=true;f.tricks={{trick,{group}}};r.update(f);f=known();f.sequence_completed=true;r.update(f);};
        land("kickflip","fliptricks");
        require(r.status(0)==ObjectiveStatus::active,"a trick of another group counted");
        land("fifty_fifty","grinds");
        require(r.status(0)==ObjectiveStatus::complete&&r.add_unique_trick(0)==1,"the first grind did not count");
        land("fifty_fifty","grinds");
        require(!r.group_complete(),"the same grind counted twice");
        land("boardslide","grinds");
        require(r.group_complete()&&r.add_unique_trick(0)==2,"the second grind did not count");
        require(r.unique_tricks(0)==std::vector<std::string>{"fifty_fifty","boardslide"}&&r.unique_tricks(9).empty(),"the counted tricks' names");
    }
    { // the story's Hall of Meat (ChallengeType 31): mode 4 lives for a bail, ContinuousWipeout runs while it is scored, and its score
      // counts when it is over: at the respawn, not when the skater is up again
        auto m=synthetic("InitVars(vars,'ticks',0); vars.ticks=vars.ticks+1; return vars.ticks>=3");
        m.challenge_type=31;
        m.objectives[0].trigger_activation_mode=4;
        m.objectives[0].triggers=objective_trigger::continuous_wipeout;
        m.objectives.push_back({"score","score","","return ObjectivePoints.GetAccumulatedPoints()>=500","synthetic"});
        m.objectives[1].triggers=objective_trigger::wiped_out;
        m.objectives[1].points_valid="return true";
        m.owned_objectives={0,1};
        ObjectiveRuntime r(m);auto f=known();r.update(f);
        const auto bail=[&](int ticks,float score){
            f.wiping_out=f.bailing=true;for(int i=0;i<ticks;++i)r.update(f);
            f.bailing=false;f.bail_score=score;r.update(f); // the respawn counts down; the skater still lies there
            f=known();r.update(f);};
        require(r.status(0)==ObjectiveStatus::enabled,"a bail objective is live without a bail");
        bail(1,300); // (its second run is the tick the bail is over)
        require(r.status(0)==ObjectiveStatus::enabled&&r.group_points(0)==300&&r.status(1)==ObjectiveStatus::active,"the first bail is wrong");
        const auto counted=only(r.take_group_events(0),Kind::points_added);
        require(counted.size()==1&&counted[0].index==1,"the goal that counts the bail does not say so");
        bail(1,300);
        require(r.status(0)==ObjectiveStatus::enabled&&r.status(1)==ObjectiveStatus::complete,"a bail did not start afresh, or its score was lost");
        (void)r.take_group_events(0);
        bail(3,0);
        require(r.group_complete()&&only(r.take_group_events(0),Kind::points_added).empty(),"the long bail did not complete it, or its 0 points were told");
    }
    {
        Mission m=synthetic("return true");
        m.flow_type=1;
        m.objectives.push_back({"reset","reset","",R"(
            if Wipeout.IsWipingOut() then Reset.ResetAllObjectives(); return false end
            return Flow.GetObjectiveStatus(0)==Flow.eObjectiveStatus.Complete
        )","synthetic"});
        m.owned_objectives={0,1};
        ObjectiveRuntime r(m);
        auto f=known();
        r.update(f);
        require(r.status(0)==ObjectiveStatus::complete,"group did not activate its second objective");
        f.wiping_out=true;
        r.update(f);
        require(r.status(0)==ObjectiveStatus::active&&!r.group_complete(),"group reset did not clear the completed objective");
        f.wiping_out=false;
        r.update(f);r.update(f);
        require(r.group_complete(),"Flow.GetObjectiveStatus could not see its own group's completed objective");
    }
    {
        auto m=synthetic(R"(
            if ObjectiveSessionMarker.JustUsedSessionMarker() then
                Flow.ActivateObjective(1)
                return Flow.GetObjectiveStatus(1)==Flow.eObjectiveStatus.Complete
            end
            Flow.DeactivateObjective(1)
            return false
        )");
        m.objectives.push_back({"dependent","dependent","","return true","synthetic"});
        m.owned_objectives={0,1};
        ObjectiveRuntime r(m);
        auto f=known();
        r.update(f);
        require(r.status(1)==ObjectiveStatus::disabled,"master objective did not deactivate its dependent");
        f.used_session_marker=true;
        r.update(f);
        require(r.status(1)==ObjectiveStatus::complete,"an objective activated in the pass did not run in it");
        r.update(f);
        require(r.group_complete(),"activated dependent did not finish its group");
    }
    {
        auto m=synthetic("InitVars(vars,'seen',false); if ObjectiveLocomotion.IsInSequence() then vars.seen=true end; return vars.seen and ObjectiveLocomotion.SequenceCompleted()");ObjectiveRuntime r(m);auto f=known();
        require(r.update(f)[0].value==false,"unexpected initial completion");f.in_sequence=true;require(r.update(f)[0].value==false,"sequence start completed");f.in_sequence=false;f.sequence_completed=true;require(r.update(f)[0].value==true,"persistent vars lost");r.reset();require(r.update(f)[0].value==false,"reset retained vars");
    }
    {
        auto m=synthetic("InitVars(vars,'seen',false); if ObjectiveLocomotion.IsInSequence() then vars.seen=true end; local done=ObjectiveLocomotion.SequenceCompleted(); return vars.seen and done");ObjectiveRuntime r(m);auto f=known();f.in_sequence=true;f.sequence_completed.reset();auto result=r.update(f)[0];require(!result.value&&!result.error.empty(),"missing telemetry guessed");
    }
    {
        auto m=synthetic("return UnknownNativeAPI.Check()");ObjectiveRuntime r(m);require(!r.update(known())[0].error.empty(),"unknown native API guessed");
    }
    {
        auto m=synthetic("while true do end; return false");ObjectiveRuntime r(m);require(r.update(known())[0].error.find("budget")!=std::string::npos,"runaway Lua not bounded");
    }
    {
        auto m=synthetic("return ObjectiveTrigger.EnteredVolume('18446744073709551614','DIST_Test|rotated')");Volume v;v.id=18446744073709551614ull;v.name="rotated";v.supported=true;v.center={4,2,1};v.half={2,1,.5f};v.axes={Point{0,0,1},Point{0,1,0},Point{-1,0,0}};m.volumes.push_back(v);ObjectiveRuntime r(m);auto f=known();f.position=v.center;
        require(r.update(f)[0].value==true,"exact GUID/rotated containment failed");require(r.update(f)[0].value==true,"entered list lost (EnteredVolume = entered since the objective went live, 0x82C65438)");f.position={40,2,1};require(r.update(f)[0].value==true,"entered list cleared by leaving");r.reset();require(r.update(f)[0].value==false,"reset kept the entered list");f.position=v.center;require(r.update(f)[0].value==true,"re-entry lost");
        require(!v.contains({4,4,1}),"oriented box outside accepted");
    }
    { // the skater's body in a box (82DD80B8): round, 0.34 m wide to each side, from just under the feet to just over the neck, along the body
        Volume v;v.supported=true;v.center={0,1,0};v.half={1,.5f,1};v.axes={Point{1,0,0},Point{0,1,0},Point{0,0,1}};
        const auto stands=[&](float x,float y,float z){return v.overlaps(Body{Point{x,y,z}});};
        require(stands(0,0,0)&&stands(0,1.51f,0)&&!stands(0,1.53f,0),"in a box from above it");
        require(stands(0,-1.02f,0)&&!stands(0,-1.04f,0),"in a box from under it");
        require(stands(1.33f,0,0)&&!stands(1.35f,0,0)&&stands(1.23f,0,1.23f)&&!stands(1.26f,0,1.26f),"in a box from beside it");
        Body lying;lying.feet={2.3f,.3f,0};lying.centre={1.5f,.3f,0};lying.neck={.95f,.3f,0};
        require(v.overlaps(lying)&&!stands(2.3f,.3f,0),"lying across a box's edge");
        const float c=std::cos(.7f),s=std::sin(.7f);v.axes={Point{c,0,s},Point{0,1,0},Point{-s,0,c}}; // turned: its corner is 1.41 m out
        const float x=std::cos(.7f+.7853982f),z=std::sin(.7f+.7853982f);
        require(stands(1.74f*x,0,1.74f*z)&&!stands(1.76f*x,0,1.76f*z),"in a turned box");
    }
    {
        auto m=synthetic("return ObjectiveTrigger.IsInVolume('17','DIST_Test|missing')");ObjectiveRuntime r(m);const auto result=r.update(known())[0];
        require(result.value==false&&result.error.empty(),"an id without a trigger record is a volume nobody is in");
    }
    {
        // ObjectiveGameInfo.SetFractionValue: the n of the card's "n/N"
        auto m=synthetic("ObjectiveGameInfo.SetFractionValue(2); return false");m.owned_objectives={0};ObjectiveRuntime r(m);r.update(known());
        require(r.group_fraction(0,0)==2&&r.group_fraction(0,1)==0,"the fraction of a goal");
    }
    {
        // ValueOnError (ExecuteScript 0x82C75EC8): a completion script that fails by itself counts as true, a hint or a points script as false
        for(const char* source:{"return 1","return nil+1","return )"}){auto m=synthetic(source);ObjectiveRuntime r(m);const auto result=r.update(known())[0];require(result.value==true&&!result.error.empty(),"a failed script is not its ValueOnError");}
        auto m=synthetic("return false");m.objectives[0].hints.push_back({"h","return 1",{{20,"","ID"}}});m.owned_objectives={0};ObjectiveRuntime r(m);r.update(known());require(r.take_events().empty(),"a failed hint counted");
    }
    {
        auto m=synthetic("return false");ObjectiveRuntime r(m);auto f=known();f.position[0]=std::numeric_limits<float>::quiet_NaN();bool rejected=false;try{r.update(f);}catch(const std::invalid_argument&){rejected=true;}require(rejected,"invalid position guessed outside");
    }
    { // ==== career chain ==== ObjectiveFlow type 1 (82C6D168): one objective active at a time; hints share the objective's vars
      // (ExecuteHintObjectives 82C755B8, first true hint only) and start their presentation events; host natives with arguments.
        Mission m;m.id="flow";m.district="DIST_Test";m.flow_type=1;m.flow_count=1;
        m.objectives.push_back({"a","a","","return vars.hint==true","flow"});
        m.objectives.back().hints.push_back({"h1","InitVars(vars,'hint',false); if ObjectDropper.IsInDropper() then vars.hint=true; return true end return false",{{20,"","ID_HINT_ONE"}}});
        m.objectives.back().hints.push_back({"h2","return true",{{21,"",""}}});
        m.objectives.back().hints_first=true;
        m.objectives.push_back({"b","b","","InitVars(vars,'list',{'x'}); return DMOs.IsGrabbingDMO()","flow"});
        m.objectives.back().activation_events.push_back({20,"","ID_ACTIVATE_B"});
        m.owned_objectives={0,1};
        ObjectiveRuntime r(m);require(r.status(0)==ObjectiveStatus::active&&r.status(1)==ObjectiveStatus::disabled,"flow 1 activated more than one objective");
        require(r.guides_up(0)&&!r.guides_up(1)&&!r.guides_up(2),"guide lines of a goal whose turn it is not");
        auto f=known();bool dropper=false,grab=false;
        f.host=[&](std::string_view api,const std::vector<NativeValue>&)->std::optional<NativeValue>{
            if(api=="ObjectDropper.IsInDropper")return NativeValue{dropper};if(api=="DMOs.IsGrabbingDMO")return NativeValue{grab};return std::nullopt;};
        r.update(f);auto ev=r.take_events();
        require(ev.size()==1&&ev[0].source=="h2"&&ev[0].events[0].type==21,"hint order / first-true rule broken");
        dropper=true;r.update(f); // h1 fires (sets vars.hint) before the completion predicate (hints_first): a completes this tick
        require(r.status(0)==ObjectiveStatus::complete&&r.status(1)==ObjectiveStatus::active,"hint vars not shared or flow not advanced");
        require(!r.guides_up(0)&&r.guides_up(1),"the guide lines did not go on to the next goal");
        ev=only(r.take_events(),Kind::presentation);require(ev.size()==2&&ev[0].events[0].arg2=="ID_HINT_ONE"&&ev[1].events[0].arg2=="ID_ACTIVATE_B","presentation events lost");
        require(!r.group_complete(),"group complete early");grab=true;r.update(f);require(r.group_complete(),"table vars / host native failed");
        f.host=nullptr;ObjectiveRuntime missing(m);missing.update(f);require(missing.status(0)==ObjectiveStatus::active,"missing host native guessed");
        ObjectiveRuntime forced(m);require(forced.force_next()&&forced.status(1)==ObjectiveStatus::active&&forced.force_next()&&forced.group_complete()&&!forced.force_next(),"force_next broken");
        forced.make_group(0,true,false);require(forced.status(0)==ObjectiveStatus::active&&!forced.guides_up(0),"a group made without guide lines has them");
    }
    { // FailureObjectives (EvaluateFailureObjectives 0x82C75490): the first true handler is reported, the ones with events of their own
      // first; the objective stays live, its graph decides
        Mission m;m.id="fail";m.district="DIST_Test";m.objectives.push_back({"a","a","","return false","fail"});
        m.objectives.back().failures.push_back({"a_failure_0","return Leader.GetDistanceToNearestAISkater() >= 50","ID_FAIL"});m.owned_objectives={0};
        m.objectives.back().failures.push_back({"a_callout","return Wipeout.IsWipingOut()","",true,{{21,"",""}}});
        ObjectiveRuntime r(m);auto f=known();f.distance_to_nearest_ai_skater=10.f;r.update(f);require(r.status(0)==ObjectiveStatus::active,"failure fired early");
        f.distance_to_nearest_ai_skater=60.f;r.update(f);auto ev=r.take_events();
        require(r.status(0)==ObjectiveStatus::active&&ev.size()==1&&ev[0].kind==Kind::failed&&r.failure_text(0,ev[0].index,ev[0].failed_index)=="ID_FAIL","failure objective not run");
        f.wiping_out=true;r.update(f);ev=r.take_events();
        require(ev.size()==2&&ev[0].kind==Kind::presentation&&ev[0].source=="a_callout"&&ev[1].kind==Kind::failed,"a failure's own events did not go first");
        Mission t;t.id="tester";t.district="DIST_Test";t.objectives.push_back({"t","t","","return DMOs.InvalidTesterID()==-1","t"});t.owned_objectives={0};
        ObjectiveRuntime tr(t);tr.update(known());require(tr.group_complete(),"DMOs.InvalidTesterID() not callable");
    }
    { // the retail bundle (private, optional): Movin' On Up runs its real scripts through the flow without a host crash
        const std::filesystem::path bundle=argc>1?argv[1]:"private/missions/University.s3mission";
        if(argc>1)require(std::filesystem::exists(bundle),"requested retail bundle is missing");
        if(std::filesystem::exists(bundle)){
            const auto catalog=Catalog::read(bundle);const auto* m=catalog.find("film_univ_09");require(m&&m->flow_type==1&&m->world=="dist_startpark_progression"&&m->asset_group=="tut_univ_01","film_univ_09 S3MIS020 fields");
            ObjectiveRuntime r(*m);auto f=known();f.position={-51.6f,0.5f,4.9f};f.set_session_marker=false;
            for(const auto& [k,v]:std::initializer_list<std::pair<const char*,double>>{{"ObjectiveLocomotion.IsOffBoard",0},{"ObjectiveLocomotion.IsOnBoard",1},{"ObjectiveLocomotion.IsOnGround",1}}){f.values[k]=v;f.booleans.insert(k);}
            f.host=[](std::string_view api,const std::vector<NativeValue>& args)->std::optional<NativeValue>{
                if(api=="DMOs.AddDMOVolumeTester")return NativeValue{0.0};if(api=="DMOs.IsDMOTesterReady")return NativeValue{true};
                if(api=="DMOs.IsDMOInVolume"||api=="DMOs.IsGrabbingDMO"||api=="DMOs.IsOverDMO")return NativeValue{false};(void)args;return std::nullopt;};
            for(int pass=0;pass<4;++pass){for(int t=0;t<5;++t)for(const auto& res:r.update(f))(void)res;r.take_events();r.force_next();}
            require(r.group_complete(),"film_univ_09 flow did not finish");
            const auto* diy=catalog.find("film_skpk_univ_01");require(diy&&!diy->objectives.empty()&&diy->objectives[1].hints.size()==2,"film_skpk_univ_01 hints");
            const auto* tut=catalog.find("tut_skpk_01");require(tut&&!tut->owned_objectives.empty(),"tutorial objective list not owned");
            if(catalog.format_version>=22){ // ==== career after the photos ==== photo_univ_05_complete (completion-level branch) and RewardData triggers
                CareerProgression career(catalog);
                for(const char* id:{"ftl_univ_02","photo_univ_08","film_univ_05","ftl_univ_03","film_univ_09","film_skpk_univ_01"})require(career.complete(id),"career chain step not admissible");
                require(career.available("photo_univ_05")&&!career.available("photo_univ_02"),"photo_univ_05 not open after DIY Skate Park");
                require(career.complete("photo_univ_05")&&career.available("photo_univ_02"),"Trick Into the Bank did not open Grind the PCU Sign");
                require(career.snapshot().actions.contains("milestone_01_complete"),"photo_univ_05_complete did not reach activate_milestones");
                require(career.complete("photo_univ_02")&&!career.available("photo_anyw_11"),"the first team photo opened without board sales");
                career.set_reward_totals(14999,0,0);career.evaluate();require(!career.available("photo_anyw_11"),"milestone_01 fired below 15000 board sales");
                career.set_reward_totals(15000,0,0);career.evaluate();require(career.available("photo_anyw_11")&&career.pending_auto_signup()==std::optional<std::string>("photo_anyw_11"),
                    "milestone_01 (15000 board sales) did not open photo_anyw_11");
                require(career.complete("photo_anyw_11")&&career.available("film_univ_02")&&career.available("race_univ_01")&&career.available("street_univ_01"),"photo_anyw_11_complete did not open the University challenges");
            }
            { // ==== Thrasher photos ==== photo_univ_05 (mode 5: a sequence entering both bank volumes with a multi_trick) and photo_univ_02
              // (grinding in the PCU sign volume, then the sequence completes; AwardSequencePointsImmediately is a request)
                const auto* ph=catalog.find("photo_univ_05");require(ph&&!ph->owned_objectives.empty(),"photo_univ_05 missing");
                const auto centre=[&](const Mission& m,std::string_view name){for(const auto& v:m.volumes)if(v.name==name&&v.supported)return v.center;throw std::runtime_error("volume missing");};
                ObjectiveRuntime r(*ph);auto f=known();f.position={0,-500,0};f.in_sequence=false;r.update(f);
                f.in_sequence=true;f.position=centre(*ph,"photo_univ_05_volume_1");r.update(f);
                const auto trick=[](std::set<std::string> groups){return std::vector<Frame::Trick>{{"trick",std::move(groups)}};};
                const auto land=[](ObjectiveRuntime& at,Frame x){x.tricks.clear();x.in_sequence=false;x.sequence_completed=true;at.update(x);};
                f.position=centre(*ph,"photo_univ_05_volume_2");f.tricks=trick({"multi_trick"});r.update(f);
                require(!r.group_complete(),"photo_univ_05 completed before the landing");
                land(r,f);
                require(r.status(ph->owned_objectives[0])==ObjectiveStatus::complete,"photo_univ_05 'Trick Into the Bank' did not complete");
                { // volume_1 is a 0.4 m slab: rolling through it at 36 m/s, never with the board in it, is an enter
                    ObjectiveRuntime s(*ph);auto x=known();auto c=centre(*ph,"photo_univ_05_volume_1");
                    x.position={c[0]-0.9f,c[1],c[2]};s.update(x);x.in_sequence=true;
                    for(const float at:{-0.9f,-0.3f,0.3f,0.9f}){x.position={c[0]+at,c[1],c[2]};s.update(x);}
                    x.position=centre(*ph,"photo_univ_05_volume_2");x.tricks=trick({"multi_trick"});s.update(x);land(s,x);
                    require(s.group_complete(),"stepping across the thin bank trigger in one tick was not an enter");
                    // A body point just under the slab's floor (the deck on the ground under the 67.92 m trigger floor) overlaps it.
                    const auto& v=*std::find_if(ph->volumes.begin(),ph->volumes.end(),[](const Volume& w){return w.name=="photo_univ_05_volume_1";});
                    require(v.overlaps(Body{Point{c[0],c[1]-v.half[1]-0.2f,c[2]}}),"body under the bank trigger floor missed it");
                    require(!v.overlaps(Body{Point{c[0]+3.f,c[1],c[2]}}),"body 3 m away overlapped the bank trigger");
                }
                // The player rolls into the first trigger and then nollies.
                // The sequence starts inside volume 1, with no new enter edge.
                r.reset();
                f=known();f.position=centre(*ph,"photo_univ_05_volume_1");r.update(f);
                f.in_sequence=true;r.update(f);
                require(!r.group_complete(),"photo finished before the second trigger and trick");
                f.position=centre(*ph,"photo_univ_05_volume_2");r.update(f);
                f.tricks=trick({"nollies","ground_tricks","multi_trick"});r.update(f);land(r,f);
                require(r.group_complete(),"photo dropped the first trigger when a nollie began inside it");
                require(!r.killed_it_complete(),"a plain nollie earned Kill It");
                if(catalog.format_version>=21){
                    require(ph->killed_it_groups.size()==1,"missing Thrasher bank Kill It group");
                    r.reset();
                    f=known();f.position=centre(*ph,"photo_univ_05_volume_1");r.update(f);
                    f.in_sequence=true;r.update(f);
                    f.position=centre(*ph,"photo_univ_05_volume_2");
                    f.tricks=trick({"nollie_flips","multi_trick"});r.update(f);land(r,f);
                    require(r.killed_it_complete(),"Thrasher bank nollie flip did not earn Kill It");
                    r.reset();
                    f=known();f.in_sequence=true;r.update(f);f.tricks=trick({"nollie_flips","multi_trick"});r.update(f);land(r,f); // elsewhere
                    f=known();f.position=centre(*ph,"photo_univ_05_volume_1");r.update(f);
                    f.in_sequence=true;r.update(f);
                    f.position=centre(*ph,"photo_univ_05_volume_2");
                    f.tricks=trick({"nollies","multi_trick"});r.update(f);land(r,f);
                    require(r.group_complete()&&!r.killed_it_complete(),"an earlier nollie flip leaked into a plain nollie sequence");
                }
                const auto* pcu=catalog.find("photo_univ_02");require(pcu&&!pcu->owned_objectives.empty(),"photo_univ_02 missing");
                ObjectiveRuntime q(*pcu);auto g=known();g.values["Grind.IsGrinding"]=0;g.booleans.insert("Grind.IsGrinding");g.values["Manual.IsManualing"]=0;g.booleans.insert("Manual.IsManualing");
                g.position={0,-500,0};q.update(g);g.in_sequence=true;g.position=centre(*pcu,"photo_univ_02_volume_1");g.values["Grind.IsGrinding"]=1;q.update(g);
                g.values["Grind.IsGrinding"]=0;g.in_sequence=false;g.sequence_completed=true;auto res=q.update(g);
                for(const auto& x:res)if(!x.error.empty())std::cout<<"photo_univ_02 "<<x.objective<<": "<<x.error<<"\n";
                require(q.status(pcu->owned_objectives[0])==ObjectiveStatus::complete,"photo_univ_02 'Grind the PCU Sign' did not complete");
                require(!q.killed_it_complete(),"a grind earned Kill It without a manual");
                if(catalog.format_version>=21){
                    require(pcu->killed_it_groups.size()==1,"missing PCU sign Kill It group");
                    q.reset();g.in_sequence=true;g.sequence_completed=false;g.values["Manual.IsManualing"]=1;q.update(g);
                    g.position=centre(*pcu,"photo_univ_02_volume_2");q.update(g);
                    g.in_sequence=false;g.sequence_completed=true;q.update(g);
                    require(q.killed_it_complete(),"a manual across the PCU sign did not earn Kill It");
                    const auto* spot=catalog.find("ots_dwtn_01");
                    require(spot&&spot->owned_point_requirement==1000&&spot->killed_it_groups.size()==1&&
                            spot->killed_it_groups.front().point_requirement==1500,"retail Planter Madness score targets are wrong");
                    ObjectiveRuntime s(*spot);
                    auto combo=known();combo.in_sequence=true;combo.position=centre(*spot,"ots_dwtn_01_spotvolume_01");s.update(combo);
                    combo.in_sequence=false;combo.sequence_completed=true;combo.sequence_score=1499;
                    s.update(combo);
                    require(s.group_complete()&&!s.killed_it_complete(),"Planter Madness awarded the wrong result below 1500");
                    s.reset();combo.sequence_score=1500;
                    combo.in_sequence=true;combo.sequence_completed=false;s.update(combo);
                    combo.in_sequence=false;combo.sequence_completed=true;s.update(combo);
                    require(s.killed_it_complete(),"Planter Madness did not Kill It at 1500");
                }
            }
            // ==== career chain teleports ==== every chain challenge has its sign-up locator and start; the walk-in teleports it turns on
            // have an exit (world, locator matrix) and an entry volume.
            for(const char* id:{"ftl_univ_02","photo_univ_08","film_univ_05","ftl_univ_03","film_univ_09","film_skpk_univ_01","tut_skpk_01","tut_skpk_02","tut_skpk_03","tut_skpk_04","tut_skpk_05"}){
                const auto* c=catalog.find(id);require(c&&c->start,"chain challenge without a sign-up locator");
                std::cout<<"CHAIN "<<id<<" "<<c->district<<" world "<<c->world<<" sign-up "<<(*c->start)[12]<<','<<(*c->start)[13]<<','<<(*c->start)[14];
                if(c->challenge_start)std::cout<<" start "<<(*c->challenge_start)[12]<<','<<(*c->challenge_start)[13]<<','<<(*c->challenge_start)[14];
                std::cout<<"\n";}
            for(const char* id:{"tele_world_to_prog_park","tele_prog_park_to_world","tele_world_to_train_park","tele_train_park_to_world"}){
                const auto* t=catalog.find(id);require(t&&t->teleport&&t->start,"chain teleport without an exit / sign-up");
                bool volume=false;for(const auto& v:t->volumes)if(v.id==t->teleport->volume)volume=v.supported;
                std::cout<<"TELEPORT "<<id<<" from "<<t->district<<" "<<(*t->start)[12]<<','<<(*t->start)[13]<<','<<(*t->start)[14]<<" -> "<<t->teleport->world<<" ("<<t->teleport->stream<<") "
                         <<t->teleport->locator<<" "<<t->teleport->transform[12]<<','<<t->teleport->transform[13]<<','<<t->teleport->transform[14]<<(volume?" volume ok":" VOLUME MISSING")<<"\n";
                require(volume,"teleport entry volume unsupported");}
        }
    }
    std::cout<<"PASS: persistent/reset vars; the objectives' own events, scores, masters, bails and unique tricks; unknown APIs; instruction bound; rotated volumes; exact64-bit GUIDs; entry edges; missing volumes; ValueOnError.\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
