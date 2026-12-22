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
Frame known(){Frame f;f.in_sequence=f.sequence_completed=f.went_off_board=f.wiping_out=f.used_session_marker=false;f.trick_groups=f.trick_groups_this_frame=std::set<std::string>{};return f;}
}
int main(int argc, char** argv){try{
    // ==== film and photo ==== TU3's evaluation: an objective runs on the messages of its evaluation triggers, on what it saw itself.
    const auto play=[](ObjectiveRuntime& r,bool in_sequence,bool landed,std::vector<std::string> tricks={},double score=0,bool bail=false){
        auto f=known();f.in_sequence=in_sequence;f.sequence_completed=landed;f.wiping_out=bail;
        auto& e=f.scoring.emplace();for(auto& t:tricks)e.tricks.push_back({t,{"flips"}});
        if(landed)e.sequence_score=score;
        return r.update(f);
    };
    {
        Mission m=synthetic("return Tricks.DidSpecificTrick('kickflip') and Tricks.DidSpecificTrickGroup('flips') and ObjectivePoints.GetSequencePoints()>=500");
        m.objectives[0].trigger_activation_mode=5;m.objectives[0].evaluation_triggers=Objective::on_sequence;m.owned_objectives={0};
        ObjectiveRuntime r(m);
        play(r,true,false,{"kickflip"});
        require(!r.group_complete(),"a landed-sequence objective completed in the air");
        play(r,false,false,{},0,true);
        play(r,true,false,{"ollie"});play(r,false,true,{},900);
        require(!r.group_complete(),"the trick of a bailed sequence counted for the next one");
        play(r,true,false,{"kickflip"});play(r,false,true,{},400);
        require(!r.group_complete(),"a sequence under the score completed the objective");
        play(r,true,false,{"kickflip"});play(r,false,true,{},500);
        require(r.group_complete(),"a landed kickflip worth 500 did not complete the objective");
    }
    {   // "n of N": the count row is evaluated when another objective completes and does not count itself; a trick counts once.
        Mission m=synthetic("local n=ObjectiveInfo.GetTotalNumCompletedObjectives(false,false) ObjectiveGameInfo.SetFractionValue(n) return n>=2");
        m.objectives[0].checkbox_row=false;m.objectives[0].evaluation_triggers=Objective::on_completion;
        const std::string unique="return ObjectiveInfo.NumUniqueTrickDone()>=ObjectiveInfo.GetTotalNumCompletedObjectives(false,false)+1";
        for(const char* name:{"a","b"}){m.objectives.push_back({name,name,"",unique,"synthetic"});m.objectives.back().evaluation_triggers=Objective::on_sequence;}
        m.owned_objectives={0,1,2};m.flow_type=1;m.flow_count=2;
        m.unique_trick_group=0xD849E0590671DABEull; // attrib_hash64("flips")
        ObjectiveRuntime r(m);
        const auto land=[&](const char* trick){play(r,true,false,{trick});play(r,false,true);r.add_last_unique_trick(0);};
        land("kickflip");
        require(r.status(1)==ObjectiveStatus::complete&&r.fraction_value()==1,"the first unique trick did not count");
        land("kickflip");
        require(r.status(2)!=ObjectiveStatus::complete,"the same trick counted twice");
        land("heelflip");
        require(r.group_complete()&&r.unique_tricks(0)==std::vector<std::string>{"kickflip","heelflip"},"two unique tricks did not complete the film");
    }
    {   // A volume id without quotes is no volume in TU3 (its text is "2.4422e+15"): false, and the rest of the script runs.
        Mission m=synthetic("return not ObjectiveTrigger.IsInVolume(2422159756723974,'DIST_Test|unquoted')");m.owned_objectives={0};
        ObjectiveRuntime r(m);r.update(known());
        require(r.group_complete(),"an unquoted volume id stopped the script");
    }
    {   // ResetAllObjectives drops every script's vars, the caller's too (film_dwtn_03 clears nothing itself after a bail).
        Mission m=synthetic("InitVars(vars,'Seen',false) if Wipeout.IsWipingOut() then Reset.ResetAllObjectives() return false end "
                            "if ObjectiveLocomotion.IsInSequence() then vars.Seen=true end return vars.Seen and ObjectiveSessionMarker.JustUsedSessionMarker()");
        m.owned_objectives={0};
        ObjectiveRuntime r(m);
        play(r,true,false);play(r,false,false,{},0,true);
        auto f=known();f.used_session_marker=true;r.update(f);
        require(!r.group_complete(),"a script kept its vars through ResetAllObjectives");
    }
    {
        // ==== own the spot ==== (mode 5, 82C71E28 / 82C71E80): the line that counts begins while the group is evaluated and lands
        // in the volume for the target; a line begun with evaluation off, a bail and a low line do not.
        Mission m=synthetic("return ObjectiveTrigger.EnteredVolume('7','DIST_Test|spot')");
        Volume spot;spot.id=7;spot.name="spot";spot.supported=true;spot.half={2,2,2};spot.axes={Point{1,0,0},Point{0,1,0},Point{0,0,1}};
        m.volumes.push_back(spot);
        m.objectives[0].trigger_activation_mode=5u;
        m.owned_objectives={0};
        m.owned_point_requirement=1000;
        ObjectiveRuntime r(m);
        auto f=known();
        const auto rolls=[&]{f.in_sequence=true;f.sequence_completed=false;f.values.erase("ObjectivePoints.GetFinishedSequenceScore");r.update(f);};
        const auto ends=[&](std::optional<double> score){f.in_sequence=false;f.sequence_completed=score.has_value();
            if(score)f.values["ObjectivePoints.GetFinishedSequenceScore"]=*score;r.update(f);};
        r.set_group_evaluation(0,false);rolls();r.set_group_evaluation(0,true);rolls();
        require(r.status(0)==ObjectiveStatus::enabled,"a line begun while the spot was not judged went live");
        ends(5000);
        require(!r.group_complete()&&r.group_points(0)==0,"a line begun while the spot was not judged counted");
        rolls();require(r.status(0)==ObjectiveStatus::active,"a line did not make the objective live");
        ends(std::nullopt);
        require(r.status(0)==ObjectiveStatus::enabled&&r.group_points(0)==0,"a bailed line stayed live");
        rolls();ends(999);
        const auto events=r.take_group_events(0);
        require(!r.group_complete()&&events.size()==1&&events[0].event.type==kNotEnoughPointsEvent,"a line one point short was not refused");
        r.reset_group(0);
        rolls();ends(1000);
        require(r.group_complete(),"a line worth the target did not own the spot");
    }
    {
        // Alternative groups may share the same objective record while requiring different scores.
        Mission m=synthetic("return true");
        m.objectives.push_back({"alternate","alternate","","return false","synthetic"});
        m.owned_objectives={0};
        m.owned_point_requirement=1000;
        m.killed_it_groups={{{1},0},{{0},1500}};
        ObjectiveRuntime r(m);
        auto f=known();
        f.values["ObjectivePoints.GetFinishedSequenceScore"]=1000;
        r.update(f);
        require(!r.group_complete()&&!r.killed_it_complete(),"unbanked score completed a group");
        f.sequence_completed=true;
        r.update(f);
        require(r.group_complete()&&!r.killed_it_complete(),"Owned It threshold crossed into Kill It");
        f.values["ObjectivePoints.GetFinishedSequenceScore"]=500;
        r.update(f);
        require(r.killed_it_complete(),"a complete alternative Kill It group was ignored");
        r.reset();
        require(!r.group_complete()&&!r.killed_it_complete(),"restart kept the old group result");
        r.update(f);
        require(!r.group_complete()&&!r.killed_it_complete(),"restart kept the old group score");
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
        require(r.status(1)==ObjectiveStatus::active,"master objective did not activate its dependent");
        r.update(f);r.update(f);
        require(r.group_complete(),"activated dependent did not finish its group");
    }
    {
        auto m=synthetic("InitVars(vars,'seen',false); if ObjectiveLocomotion.IsInSequence() then vars.seen=true end; return vars.seen and ObjectiveLocomotion.SequenceCompleted()");ObjectiveRuntime r(m);auto f=known();
        require(r.update(f)[0].value==false,"unexpected initial completion");f.in_sequence=true;require(r.update(f)[0].value==false,"sequence start completed");f.in_sequence=false;f.sequence_completed=true;require(r.update(f)[0].value==true,"persistent vars lost");r.reset();require(r.update(f)[0].value==false,"reset retained vars");
    }
    {
        auto m=synthetic("InitVars(vars,'seen',false); if ObjectiveLocomotion.IsInSequence() then vars.seen=true end; local done=ObjectiveLocomotion.SequenceCompleted(); return vars.seen and done");ObjectiveRuntime r(m);auto f=known();f.in_sequence=true;f.sequence_completed.reset();auto result=r.update(f)[0];require(!result.value&&!result.error.empty(),"missing telemetry guessed");f.in_sequence=false;f.sequence_completed=true;require(r.update(f)[0].value==false,"failed frame committed partial vars");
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
    {
        auto m=synthetic("return ObjectiveTrigger.IsInVolume('17','DIST_Test|missing')");ObjectiveRuntime r(m);require(!r.update(known())[0].error.empty(),"missing trigger guessed outside");
    }
    {
        auto m=synthetic("return 1");ObjectiveRuntime r(m);require(!r.update(known())[0].error.empty(),"nonboolean predicate accepted");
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
        auto f=known();bool dropper=false,grab=false;
        f.host=[&](std::string_view api,const std::vector<NativeValue>&)->std::optional<NativeValue>{
            if(api=="ObjectDropper.IsInDropper")return NativeValue{dropper};if(api=="DMOs.IsGrabbingDMO")return NativeValue{grab};return std::nullopt;};
        r.update(f);auto ev=r.take_events();
        require(ev.size()==1&&ev[0].source=="h2"&&ev[0].event.type==21,"hint order / first-true rule broken");
        dropper=true;r.update(f); // h1 fires (sets vars.hint) before the completion predicate (hints_first): a completes this tick
        require(r.status(0)==ObjectiveStatus::complete&&r.status(1)==ObjectiveStatus::active,"hint vars not shared or flow not advanced");
        ev=r.take_events();require(ev.size()==2&&ev[0].event.arg2=="ID_HINT_ONE"&&ev[1].event.arg2=="ID_ACTIVATE_B","presentation events lost");
        require(!r.group_complete(),"group complete early");grab=true;r.update(f);require(r.group_complete(),"table vars / host native failed");
        f.host=nullptr;ObjectiveRuntime missing(m);missing.update(f);require(missing.status(0)==ObjectiveStatus::active,"missing host native guessed");
        ObjectiveRuntime forced(m);require(forced.force_next()&&forced.status(1)==ObjectiveStatus::active&&forced.force_next()&&forced.group_complete()&&!forced.force_next(),"force_next broken");
    }
    { // FailureObjectives (EvaluateFailureObjectives 0x82C75490): the first true handler fails the objective; reset_objective revives it
        Mission m;m.id="fail";m.district="DIST_Test";m.objectives.push_back({"a","a","","return false","fail"});
        m.objectives.back().failures.push_back({"a_failure_0","return Leader.GetDistanceToNearestAISkater() >= 50","ID_FAIL"});m.owned_objectives={0};
        ObjectiveRuntime r(m);auto f=known();f.distance_to_nearest_ai_skater=10.f;r.update(f);require(r.status(0)==ObjectiveStatus::active,"failure fired early");
        f.distance_to_nearest_ai_skater=60.f;r.update(f);auto ev=r.take_events();
        require(r.status(0)==ObjectiveStatus::failed&&ev.size()==1&&ev[0].event.type==kObjectiveFailedEvent&&ev[0].event.arg2=="ID_FAIL","failure objective not run");
        r.reset_objective(0);require(r.status(0)==ObjectiveStatus::active,"reset_objective did not revive");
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
                f.position=centre(*ph,"photo_univ_05_volume_2");f.trick_groups=std::set<std::string>{"multi_trick"};r.update(f);
                require(r.status(ph->owned_objectives[0])==ObjectiveStatus::complete,"photo_univ_05 'Trick Into the Bank' did not complete");
                { // volume_1 is a 0.4 m slab: a tick that steps across it without a sample inside still enters it (swept trigger body)
                    ObjectiveRuntime s(*ph);auto x=known();auto c=centre(*ph,"photo_univ_05_volume_1");
                    x.position={c[0]-0.7f,c[1],c[2]};s.update(x);x.in_sequence=true;s.update(x);
                    x.position={c[0]+0.7f,c[1],c[2]};s.update(x);
                    x.position=centre(*ph,"photo_univ_05_volume_2");x.trick_groups=std::set<std::string>{"multi_trick"};s.update(x);
                    require(s.group_complete(),"stepping across the thin bank trigger in one tick was not an enter");
                    // A body point just under the slab's floor (the deck on the ground under the 67.92 m trigger floor) overlaps it.
                    const auto& v=*std::find_if(ph->volumes.begin(),ph->volumes.end(),[](const Volume& w){return w.name=="photo_univ_05_volume_1";});
                    require(v.overlaps({c[0],c[1]-v.half[1]-0.2f,c[2]},{c[0],c[1]-v.half[1]-0.2f,c[2]},0.3f,0.5f,1.5f),"body under the bank trigger floor missed it");
                    require(!v.overlaps({c[0]+3.f,c[1],c[2]},{c[0]+3.f,c[1],c[2]},0.3f,0.5f,1.5f),"body 3 m away overlapped the bank trigger");
                }
                // The player rolls into the first trigger and then nollies.
                // The sequence starts inside volume 1, with no new enter edge.
                r.reset();
                f=known();f.position=centre(*ph,"photo_univ_05_volume_1");r.update(f);
                f.in_sequence=true;r.update(f);
                require(!r.group_complete(),"photo finished before the second trigger and trick");
                f.position=centre(*ph,"photo_univ_05_volume_2");r.update(f);
                require(!r.group_complete(),"photo finished without a qualifying trick");
                f.trick_groups=std::set<std::string>{"nollies","ground_tricks","multi_trick"};r.update(f);
                require(r.group_complete(),"photo dropped the first trigger when a nollie began inside it");
                require(!r.killed_it_complete(),"a plain nollie earned Kill It");
                if(catalog.format_version>=21){
                    require(ph->killed_it_groups.size()==1,"missing Thrasher bank Kill It group");
                    r.reset();
                    f=known();f.position=centre(*ph,"photo_univ_05_volume_1");r.update(f);
                    f.in_sequence=true;r.update(f);
                    f.position=centre(*ph,"photo_univ_05_volume_2");
                    f.trick_groups=std::set<std::string>{"nollie_flips","multi_trick"};r.update(f);
                    require(r.killed_it_complete(),"Thrasher bank nollie flip did not earn Kill It");
                    r.reset();
                    f=known();f.position=centre(*ph,"photo_univ_05_volume_1");r.update(f);
                    f.in_sequence=true;r.update(f);
                    f.position=centre(*ph,"photo_univ_05_volume_2");
                    f.trick_groups=std::set<std::string>{"nollie_flips","multi_trick"};
                    f.sequence_trick_groups=std::set<std::string>{"nollies","multi_trick"};r.update(f);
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
                    combo.in_sequence=false;combo.sequence_completed=true;combo.values["ObjectivePoints.GetFinishedSequenceScore"]=1499;
                    s.update(combo);
                    require(s.group_complete()&&!s.killed_it_complete(),"Planter Madness awarded the wrong result below 1500");
                    s.reset();combo.values["ObjectivePoints.GetFinishedSequenceScore"]=1500;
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
    std::cout<<"PASS: persistent/reset vars; missing telemetry rollback; unknown APIs; instruction bound; rotated volumes; exact64-bit GUIDs; entry edges; missing volumes; boolean contract.\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
