// SPDX-License-Identifier: GPL-3.0-only
// Original trickdisplay2 APT script API. Read-only Rust hud_runtime.rs provides
// an independent API cross-check; no gesture-based awards or host-drawn art.
#include "skate3/assets/trick_display.hpp"
#include "skate3/assets/apt_script.hpp"
#include <cmath>
#include <stdexcept>
#include <utility>
namespace skate3::assets {
namespace {
std::string number(int value){
    auto digits=std::to_string(value);
    const auto first=value<0?1u:0u;
    for(std::size_t i=digits.size();i>first+3;){i-=3;digits.insert(i,1,',');}
    return digits;
}
AptValue array(std::vector<AptValue> v){return AptValue::of(AptScript::make_array(std::move(v)));}
}
TrickDisplayScreen::TrickDisplayScreen(std::shared_ptr<const AptMovieContext> movie):movie_(std::move(movie)){
    if(!movie_)throw std::runtime_error("Original trickdisplay2 movie missing");
    player_=std::make_unique<AptPlayer>(movie_,this);
    if(screen_.is_undefined())screen_=player_->variable(player_->root(),"screen");
    if(screen_.is_undefined())throw std::runtime_error("Original trickdisplay2 controller missing");
    const AptValue show[]={AptValue::of(false)};player_->call_method(screen_,"ScreenShow",show);player_->flush_actions();
}
TrickDisplayScreen::~TrickDisplayScreen()=default;
void TrickDisplayScreen::call(std::string_view method){player_->call_method(screen_,method,{});player_->flush_actions();}
void TrickDisplayScreen::publish(TrickDisplayInput next,TrickDisplayEvents events){
    const auto previous=std::move(input_);input_=std::move(next);
    if(previous.available!=input_.available){const AptValue args[]={AptValue::of(input_.available)};player_->call_method(screen_,"ScreenShow",args);player_->flush_actions();}
    if(!input_.available)return;
    if(!previous.available||previous.multiplier!=input_.multiplier)call("UpdateMultiplier");
    if(!previous.available||previous.sequence_score!=input_.sequence_score||previous.line_score!=input_.line_score||previous.sequence_timer!=input_.sequence_timer||previous.clean!=input_.clean||previous.sketchy!=input_.sketchy)call("UpdateTrickScoring");
    if(!previous.available||previous.stance!=input_.stance)call("UpdateStance");
    if(events.new_trick)call("RefreshTrickName");else if(events.modified_trick)call("CurrentTrickModified");
    if(events.close_tricks)call("CloseTrickDisplay");
    if(events.context_changed)call("ContextTrickDone"); // big-trick / entity popups (TrickDisplay_GetAllTrickData)
    // Original SetState event 11. Do not re-seek the timer at every render tick:
    // its gotoAndPlay must advance between changes of the integer timer sample.
    if(!previous.available||std::trunc(previous.line_time)!=std::trunc(input_.line_time)||previous.line_score!=input_.line_score)call("UpdateLineDisplay");
}
std::string TrickDisplayScreen::localize(std::string_view key)const{
    if(movie_&&movie_->localization)if(auto s=movie_->localization->find(key)){std::string out;for(char16_t c:*s)out.push_back(c<128?static_cast<char>(c):'?');return out;}
    return std::string(key);
}
void TrickDisplayScreen::set_minimal(bool on){
    if(std::exchange(minimal_,on)==on)return;
    for(const int state:{on?20:21,on?24:25}){const AptValue args[]={AptValue::of(state)};player_->call_method(screen_,"SetState",args);}
    player_->flush_actions();
}
void TrickDisplayScreen::update(double seconds){
    const auto step=std::max(1u,player_->milliseconds_per_frame())/1000.;clock_+=std::max(0.,seconds);
    for(int n=0;clock_>=step&&n<16;++n){clock_-=step;player_->advance();}
}
void TrickDisplayScreen::render(std::vector<render::UiVertex>& v,std::vector<render::UiBatch>& b)const{if(input_.available)player_->render(v,b);}
AptValue TrickDisplayScreen::global(std::string_view name){
    for(const char* object:{"ScreenManager","TrickDisplay","Tricks","HUDComponents","FELanguage"})if(name==object)return AptValue::path("_global."+std::string(name));
    if(name=="Screen_EdgeOffset")return AptValue::of(apt_hud_edge_offset());return {};
}
AptValue TrickDisplayScreen::invoke(const AptValue& object,std::string_view method,std::span<const AptValue> args){
    if(object.text=="_global.ScreenManager"&&method=="OnLoaded"){if(args.size()>1)screen_=args[1];return {};}
    if(object.text=="_global.FELanguage"&&method=="GetLanguage")return AptValue::of(apt_language());
    if(object.text=="_global.HUDComponents"&&method=="TrickDisplay_GetSequenceMultiplier")return AptValue::of(input_.multiplier);
    if(object.text=="_global.Tricks"){
        if(method=="GetLineTimerMaxPoints")return AptValue::of(input_.line_capacity);
        if(method=="GetLineTimeRemaining")return AptValue::of(std::trunc(input_.line_time));
        if(method=="GetLineScore")return AptValue::of(input_.line_score);
        // TU3 GetGeneralInfo 825C2D90, original UpdateTrickScoring consumes [2]
        // sketchy and [3] clean (not the inverse).
        if(method=="GetGeneralInfo")return array({AptValue::of(input_.sequence_score),AptValue::of(number(input_.sequence_score)),AptValue::of(input_.sketchy),AptValue::of(input_.clean),AptValue::of(input_.sequence_timer),AptValue::of(input_.line_score),AptValue::of(number(input_.line_score))});
        if(method=="GetCurrentTrickStance"){std::vector<AptValue> values;for(bool b:input_.stance)values.push_back(AptValue::of(b));return array(std::move(values));}
        if(method=="GetCurrentTrickName")return AptValue::of("#"+input_.localized_trick_name);
        if(method=="GetCurrentTrickMetrics"){std::vector<AptValue> values(input_.metrics.begin(),input_.metrics.end());values[0]=AptValue::of("#"+input_.localized_trick_name);return array(std::move(values));}
        if(method=="TrickDisplay_GetAllTrickData")return array(input_.context_tricks);
    }
    missing_.insert(object.text+"."+std::string(method));return {};
}
}
