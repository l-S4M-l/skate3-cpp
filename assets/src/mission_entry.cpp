// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/assets/mission_entry.hpp"
#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/crossbar_menu.hpp"
#include "skate3/assets/fe_format.hpp"
#include <algorithm>
#include <set>


#include <stdexcept>
namespace skate3::assets {
struct MissionEntryScreen::Movie : AptHost {
    MissionEntryModel& model;
    TextureLookup textures;
    bool is_overlay,ready=false,initialized=false,closing=false;
    std::shared_ptr<const AptMovieContext> context;
    std::unique_ptr<AptPlayer> player;
    AptValue screen;
    double clock=0;
    std::string shown;
    int state=-1;
    std::array<bool,5> shown_params{};
    std::set<std::string> missing;
    std::map<std::string,std::uint32_t,std::less<>> keys;
    const std::function<void(const std::string&)>* sound=nullptr;
    Movie(std::shared_ptr<const AptMovieContext> movie,MissionEntryModel& m,TextureLookup lookup,bool overlay):model(m),textures(std::move(lookup)),is_overlay(overlay),context(std::move(movie)){
        restart();
    }
    void restart(){
        screen={};player.reset();ready=false;closing=false;state=-1;shown.clear();clock=0;
        if(!context)throw std::runtime_error("Original mission entry movie missing");
        player=std::make_unique<AptPlayer>(context,this);
        if(screen.is_undefined())screen=player->variable(player->root(),is_overlay?"overlay":"screen");
        player->call_method(screen,"OnLoaded",{});
        if(is_overlay)ready=true;else player->root().goto_label("intro",true);
        player->flush_actions();
    }
    AptValue global(std::string_view name)override{
        for(const char* object:{"ScreenManager","Game","SignUpPoster","HUDComponents","Mission","Audio","FELanguage","StartHub","TeammateSelect"})if(name==object)return AptValue::path("_global."+std::string(name));
        if(name=="Screen_EdgeOffset")return AptValue::of(is_overlay?apt_hud_edge_offset():apt_screen_edge_offset()); // the HUD overlay reaches the screen edges
        if(const auto key=keys.find(name);key!=keys.end())return AptValue::of(static_cast<double>(key->second)); // AptUp, AptDown, AptNext ...
        if(name.starts_with("FE_SOUND_"))return AptValue::of(std::string(name)); // INFERRED (as the Challenge Map): the cue name Audio.PlaySound receives
        return {};
    }
    const AptTextureBinding* image_texture(std::string_view name)const override{return textures?textures(name):nullptr;}
    void trace(std::string_view)override{}
    AptValue invoke(const AptValue& object,std::string_view method,std::span<const AptValue> args)override{
        const auto arg=[&](std::size_t i){return i<args.size()?args[i]:AptValue{};};
        if(object.text=="_global.ScreenManager"){
            if(method=="OnLoaded"){screen=arg(1);if(screen.object)screen.object->props["Id"]=AptValue::of(1);return {};}
            if(method=="IntroComplete"){ready=true;return {};}
            if(method=="OutroComplete"){closing=false;return {};}
        }
        if(object.text=="_global.Audio"){if(method=="PlaySound"&&sound&&*sound)(*sound)(arg(0).to_string());return {};}
        if(method=="GetSignUpTitle"||method=="SignUp_GetChallengeTitle"||method=="SignUpHUD_GetChallengeName"||method=="GetTeleportTitle")return AptValue::of(model.title);
        if(method=="GetSignUpDescription")return AptValue::of(model.description);
        if(method=="CanSignUpToChallenge")return AptValue::of(model.can_accept);
        if(method=="IsDescriptionEnabled")return AptValue::of(!model.description.empty()); // 825BED88 (a race has none: its goals move up)
        if(method=="DMO_GetParams"){std::vector<AptValue> items;for(const bool b:model.dmo_params)items.push_back(AptValue::of(b));return AptValue::of(AptScript::make_array(std::move(items)));}
        if(method=="IsObjectivesEnabled")return AptValue::of(!model.objectives.empty());
        if(method=="SignUp_GetNumObjectives")return AptValue::of(static_cast<double>((arg(0).to_boolean()?model.killed_objectives:model.objectives).size()));
        if(method=="IsChallengeKillable")return AptValue::of(model.killable&&!model.killed_objectives.empty());
        if(method=="IsChallengeOwned")return AptValue::of(model.owned);
        if(method=="IsChallengeKilled")return AptValue::of(model.killed);
        if(method=="AreRewardsShownForChallenge")return AptValue::of(model.rewards_shown);
        if(method=="GetBoardSalesReward")return AptValue::of(static_cast<double>(arg(1).to_boolean()?model.killed_reward:model.owned_reward)); // (isMap, killedBlock)
        if(method=="GetCoopBoardSaleBonusReward")return AptValue::of(0.);
        if(method=="SignUp_GetObjectiveTitle"){
            const auto index=static_cast<int>(arg(0).to_number());
            const auto& rows=arg(1).to_boolean()?model.killed_objectives:model.objectives; // (index, killed)
            return AptValue::of(index>=0&&static_cast<std::size_t>(index)<rows.size()?rows[static_cast<std::size_t>(index)]:std::string{});
        }
        if(method=="GetSelectedTeammates"||method=="GetAvailableTeammates"){ // [count, name ...]
            const std::size_t slots=static_cast<std::size_t>(std::clamp(model.teammate_slots,0,2));
            std::vector<std::string> names;
            if(method=="GetAvailableTeammates")names=model.teammates;
            else if(!model.picks.empty()||model.picking){for(const int pick:model.picks)if(pick>=0&&static_cast<std::size_t>(pick)<model.teammates.size())names.push_back(model.teammates[static_cast<std::size_t>(pick)]);}
            else for(std::size_t i=0;i<(std::min)(model.teammates.size(),slots);++i)names.push_back(model.teammates[i]); // (no pick made: the first of the roster)
            std::vector<AptValue> items{AptValue::of(static_cast<int>(names.size()))};
            for(const auto& name:names)items.push_back(AptValue::of(name));
            return AptValue::of(AptScript::make_array(std::move(items)));}
        if(method=="OnMenuGetItemEnabled"||(method=="OnMenuSelect"&&model.picking)){ // the chooser's rows: (menu, 0 the team's name, then the roster); a taken one is off (825ED218)
            const int teammate=static_cast<int>(arg(1).to_number())-1;
            const bool free=!model.picking||(teammate>=0&&static_cast<std::size_t>(teammate)<model.teammates.size()&&std::find(model.picks.begin(),model.picks.end(),teammate)==model.picks.end());
            if(method=="OnMenuGetItemEnabled")return AptValue::of(free);
            if(free)model.picks.push_back(teammate);
            return AptValue{};}
        if(method=="GetNumTeammatesForChallenge")return AptValue::of(std::clamp(model.teammate_slots,1,2));
        if(method=="GetTeamName")return AptValue::of(model.team_name);
        if(method=="ShowCareerTeammates")return AptValue::of(model.team_challenge&&!model.teammates.empty());
        if(method=="HasUnlockedEnoughTeammatesForChallenge")return AptValue::of(!model.team_challenge||model.teammates.size()>=static_cast<std::size_t>((std::max)(0,model.teammate_slots)));
        if(method=="GetTeammateSelectionIndex")return AptValue::of(static_cast<int>(model.picks.size()));
        if(method=="SetTeammateMenuIndex"||method=="OnMenuHilight")return AptValue{};
        if(method=="SetCICMenuOptionIndex"){model.menu_option=static_cast<int>(arg(0).to_number());return AptValue{};}
        if(method=="GetOTLActivitiesChunk"){ // 825C19A8
            std::vector<AptValue> names,kinds;
            for(const auto& [name,kind]:model.lot_games){names.push_back(AptValue::of(name));kinds.push_back(AptValue::of(kind));}
            return AptValue::of(AptScript::make_array({AptValue::of(AptScript::make_array(std::move(names))),AptValue::of(AptScript::make_array(std::move(kinds)))}));}
        if(method=="SetSortedOTLActivityIndex"){model.lot_row=static_cast<int>(arg(0).to_number());return AptValue{};}
        if(method=="GetCICMenuOptions"&&model.pick_teammates)return AptValue::of(AptScript::make_array({AptValue::of("ID_ONLINE_HUB_START_CHALLENGE"),AptValue::of("ID_COMMON_PICK_TEAMMATES")}));
        if(method=="GetCICMenuOptions"||method=="GetCompetitors")return AptValue::of(AptScript::make_array({}));
        // These optional data services are not supplied by the local entry test.
        if(method=="IsCompetitorsEnabled"||method=="IsImageEnabled"||method=="HasTutorialNIS"||method=="GetSignUpHasStats")return AptValue::of(false);
        if(object.text=="_global.FELanguage"&&method=="GetLocalizedFormatNumberString")return AptValue::of(fe_number(arg(0).to_number()));
        missing.insert(object.text+"."+std::string(method));return {};
    }
    void update(double seconds,int requested){
        const double dt=std::max(1u,player->milliseconds_per_frame())/1000.0;clock+=seconds;
        for(int n=0;clock>=dt&&n<16;++n){clock-=dt;player->advance();}
        if(ready&&!closing&&(state!=requested||shown!=model.title)){
            const AptValue args[]={AptValue::of(requested)};player->call_method(screen,"SetState",args);player->flush_actions();state=requested;shown=model.title;initialized=true;
            shown_params=model.dmo_params;
        }else if(ready&&!closing&&state==4&&shown_params!=model.dmo_params){ // ==== object dropper ==== the rows follow the object (TU3 sends
            // SetState(4) every update while the data is a DMO's, sub_82665E88, so InitDMOHUD reads DMO_GetParams again); the port calls
            // InitDMOHUD itself when they change, which keeps the intro from starting again every frame (HOST)
            player->call_method(screen,"InitDMOHUD",{});player->flush_actions();shown_params=model.dmo_params;
        }
        if(!is_overlay&&ready&&!closing&&model.pick_key&&(state==10||(model.picking?state==30:state==20&&model.pick_teammates))){ // the list's, the chooser's or the menu's input: UpdateInput(key, controller)
            const AptValue pick_args[]={AptValue::of(static_cast<int>(model.pick_key)),AptValue::of(0)};player->call_method(screen,"UpdateInput",pick_args);player->flush_actions();}
        // The movie's reward sample text is not live career data. Keep this
        // optional authored section disabled until the reward provider exists.
        if(!is_overlay&&!model.rewards_shown){ // (with the rewards fed, the movie's InitRewards sets these itself)
            if(model.objectives.empty())if(auto* objectives=player->root().find("mContent.mChallengeInfo.mObjectives"))objectives->set_visible(false);
            for(const char* path:{"mContent.mChallengeInfo.mBoards","mContent.mChallengeInfo.mOnlineBonus"})
                if(auto* section=player->root().find(path))section->set_visible(false);
            for(const char* group:{"mOwnedObjectives","mKilledObjectives"})
                for(const char* part:{"mBoardtext","mBoardIcon","titleText"})
                    if(auto* section=player->root().find(std::string("mContent.mChallengeInfo.mObjectives.")+group+"."+part))section->set_visible(false);
        }else if(!is_overlay){
            if(model.objectives.empty())if(auto* objectives=player->root().find("mContent.mChallengeInfo.mObjectives"))objectives->set_visible(false);
        }
    }
};
MissionEntryScreen::MissionEntryScreen(std::shared_ptr<const AptMovieContext> overlay,std::shared_ptr<const AptMovieContext> poster,MissionEntryModel& model,TextureLookup textures):model_(model){
    overlay_=std::make_unique<Movie>(std::move(overlay),model,textures,true);poster_=std::make_unique<Movie>(std::move(poster),model,std::move(textures),false);poster_->sound=&sound_sink;
}
MissionEntryScreen::~MissionEntryScreen()=default;
void MissionEntryScreen::set_apt_keys(std::map<std::string,std::uint32_t,std::less<>> keys){overlay_->keys=keys;poster_->keys=std::move(keys);}
AptPlayer* MissionEntryScreen::poster_player() const{return poster_->player.get();}
AptPlayer* MissionEntryScreen::overlay_player() const{return overlay_->player.get();}
void MissionEntryScreen::update(double seconds){
    const auto view=model_.view;
    if(view==MissionEntryModel::View::confirmation&&previous_!=view)poster_->restart();
    if(previous_==MissionEntryModel::View::confirmation&&view!=previous_){poster_->closing=true;poster_->player->root().goto_label("outro",true);poster_->player->flush_actions();}
    overlay_->update(seconds,view==MissionEntryModel::View::nearby?static_cast<int>(model_.prompt):view==MissionEntryModel::View::dmo?4:0); // 4 = kActionOverlayState_DMOGrab
    if(view==MissionEntryModel::View::confirmation||poster_->closing)poster_->update(seconds,model_.picking?30:model_.lot_games.empty()?20:10); // mState_Teammate_Selection, _Normal_Sign_Up, _OTL_Sign_Up
    previous_=view;
}
void MissionEntryScreen::render(std::vector<render::UiVertex>& vertices,std::vector<render::UiBatch>& batches)const{
    if(model_.view==MissionEntryModel::View::confirmation||poster_->closing)poster_->player->render(vertices,batches);
    else if(model_.view==MissionEntryModel::View::nearby||model_.view==MissionEntryModel::View::dmo)overlay_->player->render(vertices,batches);
}
std::vector<std::u16string> MissionEntryScreen::visible_texts()const{
    std::vector<std::u16string> out;
    const auto collect=[&](const auto& self,const AptInstance& clip,bool parent_visible)->void{
        const bool visible=parent_visible&&clip.visible()&&clip.alpha()>0;
        if(visible&&clip.is_text())out.push_back(clip.text());
        clip.for_each_child([&](const AptInstance& child){self(self,child,visible);});
    };
    if(model_.view==MissionEntryModel::View::confirmation||poster_->closing)collect(collect,poster_->player->root(),true);
    else if(model_.view==MissionEntryModel::View::nearby||model_.view==MissionEntryModel::View::dmo)collect(collect,overlay_->player->root(),true);
    return out;
}
std::vector<std::string> MissionEntryScreen::warnings()const{std::vector<std::string> out;for(auto* m:{overlay_.get(),poster_.get()}){out.insert(out.end(),m->player->warnings().begin(),m->player->warnings().end());out.insert(out.end(),m->missing.begin(),m->missing.end());}return out;}
ChallengeObjectivesScreen::ChallengeObjectivesScreen(std::shared_ptr<const AptMovieContext> movie,const MissionEntryModel& model)
    :RetailScreen(std::move(movie),"ChallengeObjectives",{"Mission","SignUpPoster"}),model_(model){rebuild_each_open_=true;} // (the movie's constructor reads the title)
void ChallengeObjectivesScreen::on_open(){set_state(1);} // 825EC7E8: mState_UpdateObjectives
bool ChallengeObjectivesScreen::on_input(FeInput in){
    if(in!=FeInput::back)return false;
    play_sound("FE sound 0x4CC8B818");return true;
}
std::optional<AptValue> ChallengeObjectivesScreen::native(std::string_view object,std::string_view method,std::span<const AptValue> args){
    if(object=="FELanguage"&&method=="GetLocalizedFormatNumberString"&&!args.empty())return text(format_number(static_cast<std::int64_t>(args[0].to_number())));
    if(object!="Mission"&&object!="SignUpPoster")return std::nullopt;
    if(method=="GetTitle"||method=="GetSignUpTitle")return AptValue::of(model_.title); // (the second: a heading the page hides)
    if(method=="GetCurrentChallengeObjectives"){ // 825BF358: [the Own it rows, the Kill it rows, both tiers' board sales], rows = [count, text, done, ...]
        const auto rows=[](const std::vector<std::string>& texts,const std::vector<bool>& done){
            std::vector<AptValue> out{AptValue::of(static_cast<int>(texts.size()))};
            for(std::size_t i=0;i<texts.size();++i){out.push_back(AptValue::of(texts[i]));out.push_back(AptValue::of(i<done.size()&&done[i]));}
            return array(std::move(out));};
        return array({rows(model_.objectives,model_.done),rows(model_.killed_objectives,model_.killed_done),AptValue::of(static_cast<double>(model_.owned_reward)),AptValue::of(static_cast<double>(model_.killed_reward))});}
    if(method=="IsCurrentChallengeKillable")return AptValue::of(model_.killable);
    if(method=="IsCurrentChallengeOwned")return AptValue::of(model_.owned);
    if(method=="IsCurrentChallengeKilled")return AptValue::of(model_.killed);
    if(method=="IsCurrentChallengeOwnedReplay")return AptValue::of(model_.kill_replay?1:0); // the replay type: mReplayTypeOwned = 0
    return std::nullopt;
}
}
