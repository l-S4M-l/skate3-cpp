#include "../../viewer/examples/pause_menu_host.hpp"
#include <iostream>
#include <stdexcept>
using namespace skate3;
void check(bool v,const char* message){if(!v)throw std::runtime_error(message);}
int main(){try{
    auto resources=viewer::host::PauseMenuHost::load({});check(bool(resources),"Frontend unavailable");
    auto* hud=resources->trick_display_screen();check(hud!=nullptr,"Original trickdisplay2 unavailable");
    std::vector<render::UiVertex> vertices;std::vector<render::UiBatch> batches;
    hud->render(vertices,batches);check(vertices.empty(),"HUD displayed sample values without a scoring provider");
    assets::TrickDisplayInput input;input.available=true;input.line_capacity=500.f;input.line_time=5.4f;input.sequence_timer=5;
    input.sequence_score=1234;input.line_score=12345;input.localized_trick_name="Kickflip";input.clean=true;
    input.metrics={assets::AptValue::of("Kickflip"),assets::AptValue::of(false),assets::AptValue::of(false),assets::AptValue::of(false),assets::AptValue::of(true)};
    hud->publish(input,{true,false,false});for(int i=0;i<40;++i)hud->update(.016);
    std::vector<std::u16string> text;
    const auto collect=[&](const auto& self,const assets::AptInstance& node)->void{if(!node.visible()||node.alpha()<=0)return;if(node.is_text())text.push_back(node.text());node.for_each_child([&](const assets::AptInstance& c){self(self,c);});};
    collect(collect,hud->player()->root());
    const auto contains=[&](std::u16string_view s){return std::any_of(text.begin(),text.end(),[&](const auto& t){return t.find(s)!=std::u16string::npos;});};
    for(const auto& t:text){std::string ascii;for(char16_t c:t)ascii.push_back(static_cast<char>(c));std::cout<<"HUD_TEXT "<<ascii<<'\n';}
    for(const auto& w:hud->missing())std::cout<<"HUD_MISSING "<<w<<'\n';
    for(const auto& w:hud->player()->warnings())std::cout<<"HUD_WARNING "<<w<<'\n';
    check(contains(u"Kickflip"),"Original movie did not consume the published trick name");
    check(contains(u"1,234"),"Original score text not populated/formatted");
    check(contains(u"12,345"),"Original line score text not populated/formatted");
    hud->render(vertices,batches);check(!vertices.empty()&&!batches.empty(),"Original HUD geometry empty");
    // a lesson's small display: the trick's name without the score, and all of it again
    hud->set_minimal(true);text.clear();collect(collect,hud->player()->root());
    check(contains(u"Kickflip")&&!contains(u"1,234"),"The small display shows the score or no trick name");
    hud->set_minimal(false);text.clear();collect(collect,hud->player()->root());check(contains(u"1,234"),"The score did not come back");
    // A sketchy landing plays mcScore 'sketchy' and mSketchy 'sketchy': the SKETCHY label is tinted by the placement
    // bias 00C71313 (red), not drawn black (TU3 sub_825D4138 decodes bias bytes unsigned).
    input.clean=false;input.sketchy=true;hud->publish(input);for(int i=0;i<12;++i)hud->update(.016);
    vertices.clear();batches.clear();hud->render(vertices,batches);
    const auto red=std::count_if(vertices.begin(),vertices.end(),[](const render::UiVertex& v){return v.colour[3]>.2f&&v.colour[0]>.7f&&v.colour[1]<.15f&&v.colour[2]<.15f;});
    check(red>0,"SKETCHY label not tinted red by its placement bias");
    input.available=false;hud->publish(input);vertices.clear();batches.clear();hud->render(vertices,batches);check(vertices.empty(),"Unavailable HUD leaked stale score");
    std::cout<<"PASS original trick display host\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
