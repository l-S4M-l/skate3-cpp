// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/assets/welcome_setup.hpp"
#include "skate3/assets/apt_script.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
namespace skate3::assets {
WelcomeSetupScreen::WelcomeSetupScreen(std::shared_ptr<const AptMovieContext> movie,WelcomeSetupModel& model):movie_(std::move(movie)),model_(model){
    if(!movie_)throw std::invalid_argument("Original welcome movie missing");
    player_=std::make_unique<AptPlayer>(movie_,this);
    if(screen_.is_undefined())screen_=player_->variable(player_->root(),"screen");
    if(screen_.is_undefined())throw std::runtime_error("Original welcome controller missing");
    player_->flush_actions();
}
void WelcomeSetupScreen::present_state(int state){
    const AptValue args[]={AptValue::of(state)};
    player_->call_method(screen_,"SetState",args);player_->flush_actions();fit_description();
}
void WelcomeSetupScreen::fit_description(){
    // The original APT marks this word-wrapped blurb autoSize=center. The host renderer expands
    // it past its authored viewport; restore the original box origin and wrap within its bounds.
    auto* field=player_->root().find("mContainer.mContent.mBlurb.blurbText");
    if(!field||!field->is_text())throw std::runtime_error("Original welcome description field missing");
    field->set_auto_size("none");field->set_x(-28.f);
}
void WelcomeSetupScreen::open(){
    open_=true;intro_complete_=leaving_=false;clock_=0;released_={};
    state_=model_.welcome_complete?10:0;
    player_->call_method(screen_,"OnLoaded",{});
    player_->root().goto_label("intro",true);player_->flush_actions();present_state(state_);
}
bool WelcomeSetupScreen::input(FeInput input){
    if(!ready())return false;
    if(state_==0){
        if(input==FeInput::up||input==FeInput::down){
            const AptValue args[]={AptValue::of(input==FeInput::up?key_up:key_down),AptValue::of(0)};
            player_->call_method(screen_,"UpdateInput",args);player_->flush_actions();fit_description();return true;
        }
        if(input==FeInput::select){
            auto* menu=player_->root().find("mContainer.mContent.mMenu");
            if(!menu)throw std::runtime_error("Original welcome difficulty menu missing");
            const auto selected=player_->call_method(AptValue::of(menu),"GetValue",{}).to_number();
            if(!std::isfinite(selected)||selected<0||selected>2||selected!=std::floor(selected))throw std::runtime_error("Original welcome selection outside0..2");
            model_.difficulty=static_cast<int>(selected);state_=1;present_state(state_);return true;
        }
    } else if(state_==1||state_==2){
        if(input==FeInput::left||input==FeInput::right){state_=state_==1?2:1;present_state(state_);return true;}
        if(input==FeInput::select){model_.camera_height=state_==1?0:1;state_=3;return true;}
    } else if(state_==10&&input==FeInput::select){leave();return true;} // FE 10, the new team page: A only
    return false;
}
void WelcomeSetupScreen::leave(){leaving_=true;player_->root().goto_label("outro",true);player_->flush_actions();}
void WelcomeSetupScreen::preview_released(unsigned producer){
    if(producer>=released_.size())throw std::out_of_range("Welcome preview producer outside0..1");
    if(state_!=3)throw std::logic_error("Welcome preview release before confirmation");
    released_[producer]=true;
    if(released_[0]&&released_[1]){model_.welcome_complete=true;leave();}
}
void WelcomeSetupScreen::update(double seconds){
    if(!open_)return;
    if(!std::isfinite(seconds)||seconds<0)throw std::invalid_argument("Invalid welcome clock");
    clock_+=seconds*1000.;const auto step=player_->milliseconds_per_frame();
    if(!step)throw std::runtime_error("Original welcome has zero frame duration");
    while(clock_>=step){clock_-=step;player_->advance();}
}
void WelcomeSetupScreen::render(std::vector<render::UiVertex>& v,std::vector<render::UiBatch>& b) const {if(open_)player_->render(v,b);}
AptValue WelcomeSetupScreen::global(std::string_view name){
    if(name=="AptUp")return AptValue::of(key_up);
    if(name=="AptDown")return AptValue::of(key_down);
    if(name=="Screen_EdgeOffset")return AptValue::of(apt_screen_edge_offset());
    for(const char* object:{"ScreenManager","TeamManagement","Audio","FELanguage","Game"})if(name==object)return AptValue::path("_global."+std::string(name));
    if(name.starts_with("FE_SOUND_"))return AptValue::of(std::string(name));
    return {};
}
const AptTextureBinding* WelcomeSetupScreen::image_texture(std::string_view name) const {
    const auto found=image_slots_.find(name);
    if(found!=image_slots_.end())return found->second;
    const auto* direct=textures?textures(name):nullptr;
    if(direct)return direct;
    if(texture_requests_.insert(std::string(name)).second)std::cout<<"WELCOME_IMAGE_CLIP_UNBOUND name="<<name<<"\n";
    return nullptr;
}
AptValue WelcomeSetupScreen::invoke(const AptValue& object,std::string_view method,std::span<const AptValue> args){
    auto arg=[&](std::size_t index){return index<args.size()?args[index]:AptValue{};};
    if(object.text=="_global.ScreenManager"){
        if(method=="OnLoaded"){if(args.size()>1)screen_=args[1];return {};}
        if(method=="IntroComplete"){intro_complete_=true;return {};}
        if(method=="OutroComplete"){if(leaving_)open_=leaving_=false;return {};}
    }
    if(object.text=="_global.TeamManagement"&&method=="GetNewTeamState")return AptValue::of(model_.welcome_complete?10:0);
    if(object.text=="_global.Game"){
        if(method=="ImageRenderer_ReserveNextFreeIndex")return AptValue::of(static_cast<double>(next_image_index_++));
        if(method=="ImageRenderer_Load"||method=="ImageRenderer_LoadAssetByName"||method=="ImageRenderer_LoadAsset"){
            const auto asset=arg(0).to_string();
            const auto index=AptScript::number_to_string(arg(1).to_number());
            const auto* texture=asset.empty()||!textures?nullptr:textures(asset);
            if(texture){image_slots_[index]=texture;std::cout<<"WELCOME_IMAGE_BOUND slot="<<index<<" asset="<<asset<<"\n";}
            else {missing_.insert("image asset "+asset);std::cout<<"WELCOME_IMAGE_UNAVAILABLE slot="<<index<<" asset="<<asset<<"\n";}
            return {};
        }
        if(method=="ImageRenderer_Unload"||method=="ImageRenderer_FreeImageIndex"){
            image_slots_.erase(AptScript::number_to_string(arg(0).to_number()));return {};
        }
        if(method=="ImageRenderer_LockAspectRatio"||method=="OnMenuHilight")return {};
        if(method=="OnMenuGetItemEnabled")return AptValue::of(true);
    }
    if(object.text=="_global.Audio"){if(method=="PlaySound"&&sound_sink)sound_sink(arg(0).to_string());return {};}
    if(object.text=="_global.FELanguage"&&method=="GetLanguage")return AptValue::of(apt_language());
    if(object.text=="_global.Game"&&method=="OnMenuGetItemEnabled")return AptValue::of(true); // All three authored welcome answers are enabled.
    if(object.text=="_global.Game"&&(method=="OnMenuHilight"||method=="OnMenuSelect"))return {};
    missing_.insert(object.text+"."+std::string(method));return {};
}
}
