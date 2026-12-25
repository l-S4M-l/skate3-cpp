#include "../../viewer/examples/pause_menu_host.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace skate3;
void check(bool v,const char* message){if(!v)throw std::runtime_error(message);}
int main(){try{
    auto resources=viewer::host::PauseMenuHost::load({});check(bool(resources),"Frontend unavailable");
    const auto& starter=resources->spawn_skater_model().rows;
    check(starter.size()==6,"New profile must contain player plus three native starter recipes and two headers");
    check(starter[2].name==u"Other Skaters:","Locked pros must not produce an empty Pro Skaters header");
    check(starter[3].recipe=="cuz"&&starter[4].recipe=="seb"&&starter[5].recipe=="shingo","New-profile roster does not match native unlock seeds");
    const auto gates=viewer::host::resolve_demo_asset("private/mission-data/character-unlocks.tsv");
    const auto terry=viewer::host::completion_character_unlocks(gates,{"film_indu_05"});
    check(terry==std::vector<std::string>{"terry_kennedy"},"Terry must come from his original first-completion reward");
    const auto tour=viewer::host::completion_character_unlocks(gates,{"ftl_indu_02"});
    check(std::find(tour.begin(),tour.end(),"terry_kennedy")==tour.end(),"NPC presence must not grant a character unlock");
    assets::NativeUnlockChunk saved;saved.unlock(1,assets::native_unlock_name_hash("terry_kennedy"));
    check(viewer::host::saved_character_unlocks(saved,viewer::host::resolve_demo_asset("private/menu/freeplay-roster.txt"))==terry,"Native saved category/hash admission differs from original reward admission");
    { // DLC unlock files (LoadUnlocksFromFiles 0x82505220): a CHARACTERS grant admits its roster recipe, another category's does not,
      // and a granted name outside the roster (Skate.Create's slappy) adds no row
        assets::CasSources dlc;
        dlc.dlc_unlocks={{assets::unlock_characters,assets::native_unlock_name_hash("andrew_reynolds")},{assets::unlock_gestures,assets::native_unlock_name_hash("chris_cole")},
                         {assets::unlock_characters,assets::native_unlock_name_hash("slappy")}};
        const auto with_dlc=viewer::host::saved_character_unlocks(saved,viewer::host::resolve_demo_asset("private/menu/freeplay-roster.txt"),&dlc);
        check(with_dlc==std::vector<std::string>{"andrew_reynolds","terry_kennedy"},"DLC CHARACTERS grants must admit exactly their roster recipes");
    }
    viewer::host::PauseMenuOptions earned;earned.unlocked_skater_recipes=terry;
    check(!resources->can_reuse_for(earned),"Newly earned character kept stale cached roster");
    const auto unlocked=viewer::host::PauseMenuHost::load(earned);
    check(std::any_of(unlocked->spawn_skater_model().rows.begin(),unlocked->spawn_skater_model().rows.end(),[](const auto& row){return row.recipe=="terry_kennedy";}),"Genuine completion reward missing from roster");
    auto* screen=resources->freeskate_options_screen();check(screen!=nullptr,"Original freeskate_options unavailable");
    check(resources->freeskate_options_model().traffic==1.f&&resources->freeskate_options_model().pedestrians==1.f&&resources->freeskate_options_model().ai_skaters,"Fresh population settings differ from native common backend defaults");
    resources->freeskate_options_model().traffic=0.5f;resources->freeskate_options_model().pedestrians=0.5f; // Non-default saved-profile fixture.
    screen->open();for(int i=0;i<60;++i)screen->update(.016);
    check(screen->ready(),"Intro never completed");
    std::vector<std::u16string> text;
    const auto collect=[&](const auto& self,const assets::AptInstance& node)->void{if(!node.visible()||node.alpha()<=0)return;if(node.is_text())text.push_back(node.text());node.for_each_child([&](const assets::AptInstance& c){self(self,c);});};
    const auto dump=[&]{text.clear();collect(collect,screen->player()->root());for(const auto& t:text){std::string a;for(char16_t c:t)a.push_back(c<128?static_cast<char>(c):'?');std::cout<<"FSO_TEXT "<<a<<'\n';}};
    dump();
    for(const auto& w:screen->missing())std::cout<<"FSO_MISSING "<<w<<'\n';
    for(const auto& w:screen->player()->warnings())std::cout<<"FSO_WARNING "<<w<<'\n';
    check(!text.empty(),"Original movie drew no text");
    std::vector<render::UiVertex> v;std::vector<render::UiBatch> b;screen->render(v,b);check(!v.empty(),"No geometry");
    screen->input(assets::FeInput::right);for(int i=0;i<10;++i)screen->update(.016);
    check(assets::FreeSkateOptionsScreen::displayed_bars(screen->editing().traffic)==6,"Right did not raise traffic");
    screen->input(assets::FeInput::down);screen->input(assets::FeInput::left);
    check(assets::FreeSkateOptionsScreen::displayed_bars(screen->editing().pedestrians)==4,"Pedestrian row did not change");
    screen->input(assets::FeInput::down);screen->input(assets::FeInput::left);
    check(!screen->editing().ai_skaters,"AI skaters did not switch off");
    screen->input(assets::FeInput::left);check(screen->editing().ai_skaters,"Repeated left must toggle AI on");
    screen->input(assets::FeInput::right);check(!screen->editing().ai_skaters,"Right must toggle AI off");
    screen->input(assets::FeInput::right);check(screen->editing().ai_skaters,"Repeated right must toggle AI on");
    check(resources->freeskate_options_model().traffic==0.5f&&resources->freeskate_options_model().pedestrians==0.5f,"Edits leaked into saved settings before Back");
    screen->input(assets::FeInput::back);for(int i=0;i<60;++i)screen->update(.016);screen->open();for(int i=0;i<60;++i)screen->update(.016);
    check(resources->freeskate_options_model().selection==0,"Options entry must reset selection to Traffic");
    check(assets::FreeSkateOptionsScreen::displayed_bars(screen->editing().traffic)==6&&assets::FreeSkateOptionsScreen::displayed_bars(screen->editing().pedestrians)==4,"Options reopening must retain saved values");
    for(int i=0;i<20;++i)screen->input(assets::FeInput::left);
    check(screen->editing().traffic==0.f,"Density underflow did not snap to zero");
    for(int i=0;i<20;++i)screen->input(assets::FeInput::right);
    check(screen->editing().traffic==1.f,"Density overflow did not clamp to one");
    screen->close();for(int i=0;i<60;++i)screen->update(.016);screen->open();for(int i=0;i<60;++i)screen->update(.016);
    check(assets::FreeSkateOptionsScreen::displayed_bars(screen->editing().traffic)==6,"Non-Back screen teardown incorrectly committed edits");
    for(int i=0;i<10;++i)screen->update(.016);dump();
    for(const bool answered:{true,false}){ // a question asked in play (a walk-in teleporter's) opened the pause menu once it was answered
        auto host=viewer::host::PauseMenuHost::load({});check(host->has_park_popup(),"The game's popup is unavailable");
        const auto wait=[&](int frames){for(int i=0;i<frames;++i)host->update_for_test(.016);};
        int told=-1;
        host->show_park_popup("#Go in?",{"ID_COMMON_NO","ID_COMMON_YES"},1,[&](int option){told=option;},"#Door",assets::PopupWait{true,[&]{told=5;}});
        wait(90);check(host->active(),"A question did not come up in play");
        host->input(answered?assets::FeInput::select:assets::FeInput::back);wait(300);
        check(told==(answered?1:5)&&!host->active(),"A question answered in play, or left with B, must go back to play");
    }
    { // Career pause menu: Free Play row -> skater picker (spawnskater) -> options -> back -> back
        auto host=viewer::host::PauseMenuHost::load({});host->toggle();for(int i=0;i<90;++i)host->update_for_test(.016);
        for(int row=0;row<8&&host->selected_crossbar_item()!="SoloFreeskate";++row){host->input(assets::FeInput::down);for(int i=0;i<20;++i)host->update_for_test(.016);}
        check(host->selected_crossbar_item()=="SoloFreeskate","Career crossbar has no SoloFreeskate row");
        const auto step=[&](assets::FeInput k){host->input(k);for(int i=0;i<90;++i)host->update_for_test(.016);};
        step(assets::FeInput::select);
        if(host->spawn_skater_screen()){
            check(host->in_spawn_skater(),"Career Free Play row did not push the skater picker");
            std::vector<std::u16string> picker_text;
            const auto collect_picker=[&](const auto& self,const assets::AptInstance& node)->void{if(!node.visible()||node.alpha()<=0)return;if(node.is_text())picker_text.push_back(node.text());node.for_each_child([&](const assets::AptInstance& c){self(self,c);});};
            collect_picker(collect_picker,host->spawn_skater_screen()->player()->root());
            for(const auto& t:picker_text){std::string a;for(char16_t c:t)a.push_back(c<128?static_cast<char>(c):'?');std::cout<<"SPAWN_TEXT "<<a<<'\n';}
            for(const auto& w:host->spawn_skater_screen()->missing())std::cout<<"SPAWN_MISSING "<<w<<'\n';
            std::cout<<"SPAWN_KEYS "<<host->spawn_skater_screen()->key_up<<" "<<host->spawn_skater_screen()->key_down<<'\n';
            const auto highlighted=[&](std::u16string_view name){
                bool selected=false;
                const auto visit=[&](const auto& self,const assets::AptInstance& node)->void{
                    const auto* title_container=node.child("mTitle");
                    const auto* title=title_container?title_container->child("TEXTLABEL"):nullptr;const auto* glow=node.child("mGlow");
                    if(title&&glow&&title->text()==name&&glow->visible())selected=true;
                    node.for_each_child([&](const assets::AptInstance& c){self(self,c);});
                };visit(visit,host->spawn_skater_screen()->player()->root());return selected;
            };
            check(highlighted(u"The Legend"),"Initial player highlight missing");
            step(assets::FeInput::down);check(host->spawn_skater_model().highlight==3,"Picker highlight did not move past the header");
            check(highlighted(u"Cuz"),"Selected starter skater's original glow did not move");
            check(!highlighted(u"The Legend"),"Previous skater retained its selected glow");

            step(assets::FeInput::option); // X = Settings
        }
        check(host->in_free_skate_options(),"Settings (X) did not reach the options screen");
        step(assets::FeInput::back);
        if(host->spawn_skater_screen()){check(host->in_spawn_skater(),"Back from options did not return to the picker");step(assets::FeInput::back);}
        check(!host->in_spawn_skater()&&!host->in_free_skate_options(),"Back did not return to the crossbar");
        std::cout<<"FSO_CAREER_ROUTE ok\n";
        // The character-creator set: the viewer reopens the picker there (open_spawn_picker). TU3 B (8264DF18 key 3 -> Flow message 140
        // -> 827064D8 PopState(62)) re-enters the crossbar under it, which keeps its tab and row (OnEnter 8261ACA8), over the world the set
        // was loaded over. The set is its own scene here: B there must not reopen the crossbar over the set; the arrival back in the
        // world opens it (deck viewer --menu-open 1) on the Free Play row.
        if(host->spawn_skater_screen()){
            check(host->in_crossbar()&&host->selected_crossbar_item()=="SoloFreeskate","Crossbar lost the Free Play row");
            step(assets::FeInput::select);check(host->in_spawn_skater(),"Free Play row did not push the picker again");
            host->prepare_mode("Career"); // entering the set (main.cpp: the reused host)
            host->open_spawn_picker();for(int i=0;i<90;++i)host->update_for_test(.016);
            check(host->in_spawn_skater(),"The set did not open the picker");
            step(assets::FeInput::back);
            check(!host->in_spawn_skater()&&!host->in_crossbar()&&!host->active(),"B in the set must close the picker without opening the crossbar over the set");
            host->prepare_mode("Career"); // back in the world (main.cpp: the reused host), --menu-open 1
            host->toggle();for(int i=0;i<90;++i)host->update_for_test(.016);
            check(host->in_crossbar()&&host->active(),"Back from the set did not land on the pause menu");
            check(host->selected_crossbar_item()=="SoloFreeskate","The pause menu did not come back on the Free Play row");
            std::cout<<"FSO_SET_BACK ok\n";
        }
    }
    // Crossbar route: the SoloFreeskateOptions row of the Free Play crossbar pushes this screen.
    {
        viewer::host::PauseMenuOptions o;o.crossbar_mode="FreePlay";
        auto host=viewer::host::PauseMenuHost::load({});check(bool(host),"Free Play frontend unavailable");
        host->prepare_mode(o.crossbar_mode); // Reused movies must select the original FreePlay tables/routes.
        host->toggle();for(int i=0;i<90;++i)host->update_for_test(.016);
        bool found=false;
        for(int tab=0;tab<12&&!found;++tab){
            for(int row=0;row<16&&!found;++row){
                std::cout<<"FSO_ROW "<<host->selected_crossbar_item()<<'\n';
                if(host->selected_crossbar_item()=="SoloFreeskateOptions"){found=true;break;}
                host->input(assets::FeInput::down);for(int i=0;i<30;++i)host->update_for_test(.016);
            }
            if(!found){host->input(assets::FeInput::right);for(int i=0;i<30;++i)host->update_for_test(.016);}
        }
        std::cout<<(found?"FSO_ROUTE row found\n":"FSO_ROUTE row NOT reachable in FreePlay mode\n");
        if(found){
            host->input(assets::FeInput::select);for(int i=0;i<90;++i)host->update_for_test(.016);
            check(host->in_spawn_skater(),"Free Play row must reopen character selection");
            host->input(assets::FeInput::option);for(int i=0;i<90;++i)host->update_for_test(.016);
            check(host->in_free_skate_options(),"Picker X must open settings");
            host->input(assets::FeInput::back);for(int i=0;i<90;++i)host->update_for_test(.016);
            check(!host->in_free_skate_options(),"Back did not pop the screen");
        }
    }
    {
        viewer::host::PauseMenuOptions o;o.crossbar_mode="FreePlay";
        auto host=viewer::host::PauseMenuHost::load(o);host->toggle();
        const auto wait=[&]{for(int i=0;i<90;++i)host->update_for_test(.016);};wait();
        bool found=false;
        for(int tab=0;tab<12&&!found;++tab){
            for(int row=0;row<16&&!found;++row){
                if(host->selected_crossbar_item()=="ResumeCareer"){found=true;break;}
                host->input(assets::FeInput::down);wait();
            }
            if(!found){host->input(assets::FeInput::right);wait();}
        }
        check(found,"FreePlay has no Resume Career route");
        host->input(assets::FeInput::select);wait();
        check(host->take_resume_career_request(),"Resume Career did not publish a mode transition");
        check(!host->take_resume_career_request(),"Resume Career request was not consumed");
    }
    // ==== Call Skater ==== (research/CALL_SKATER.md) the crossbar's SkateWith row (StartHub 8261BC30 kind 37: Flow message 82, state 62
    // in mode 100). The list from db.big: no You group (OnEnter 8264D958), pros by 8264D4C8 (flag 0x1B05CA19 + the unlock: no Coach
    // Frank), IP skaters by the flag alone (Cuz, Seb; not Shingo). In the set: B closes it without a crossbar, the return reopens the
    // crossbar on the row; three called skaters: A opens the limit popup and the screen stays; A on a called skater still leaves.
    {
        viewer::host::PauseMenuOptions o;o.all_skaters=true;
        if(const auto big=viewer::host::resolve_demo_asset("skate 3 data/game/data/big");std::filesystem::exists(big/"db.big"))o.game_big_dir=big;
        auto host=viewer::host::PauseMenuHost::load(o);check(bool(host),"Call Skater frontend unavailable");
        if(!host->skate_with_screen())std::cout<<"CALL_SKATER SKIP: no spawnskater movie\n";
        else{
            const auto wait=[&]{for(int i=0;i<90;++i)host->update_for_test(.016);};
            const auto has=[&](std::string_view recipe){const auto& r=host->skate_with_model().rows;return std::any_of(r.begin(),r.end(),[&](const auto& row){return !row.header&&row.recipe==recipe;});};
            check(!has("player"),"Call Skater must not list the player (group 0 is cleared in mode 100)");
            if(o.game_big_dir){
                check(has("andrew_reynolds")&&has("chris_haslam")&&has("colin_mckay"),"Call Skater lost unlocked pros");
                check(!has("coach_frank"),"Coach Frank fails 8264D4C8 (flag 0x1B05CA19 false) and must not be listed");
                check(has("cuz")&&has("seb")&&!has("shingo"),"IP skaters must follow flag 0x1B05CA19 alone (Cuz, Seb)");
                const auto& rows=host->skate_with_model().rows;
                const auto at=[&](std::string_view recipe){return std::find_if(rows.begin(),rows.end(),[&](const auto& r){return r.recipe==recipe;})-rows.begin();};
                check(at("chris_haslam")+1==at("colin_mckay"),"Pros must sort by name with Coach Frank absent (retail capture: Chris Haslam, Colin McKay)");
                check(rows.front().header&&!rows.front().name.empty(),"Call Skater must open on a group heading");
            }else std::cout<<"CALL_SKATER no db.big: list checks skipped\n";
            host->toggle();wait();
            bool found=false;
            for(int tab=0;tab<12&&!found;++tab){
                for(int row=0;row<16&&!found;++row){if(host->selected_crossbar_item()=="SkateWith"){found=true;break;}host->input(assets::FeInput::down);for(int i=0;i<30;++i)host->update_for_test(.016);}
                if(!found){host->input(assets::FeInput::right);for(int i=0;i<30;++i)host->update_for_test(.016);}
            }
            check(found,"Career crossbar has no Call Skater (SkateWith) row");
            host->input(assets::FeInput::select);wait();
            check(host->in_skate_with(),"Call Skater row did not push the screen");
            const int first=host->skate_with_model().highlight;
            check(first>=0&&!host->skate_with_model().rows[static_cast<std::size_t>(first)].header,"Call Skater did not highlight a skater");
            host->prepare_mode("Career"); // entering the set (main.cpp: the reused host)
            check(host->open_skate_with_over_set(first),"The set did not open Call Skater");wait();
            check(host->in_skate_with()&&!host->in_crossbar(),"Call Skater in the set must have no crossbar under it");
            host->input(assets::FeInput::back);
            check(!host->in_skate_with()&&!host->in_crossbar()&&host->skate_with_screen()->left(),"B in the set must leave Call Skater without the crossbar");
            host->prepare_mode("Career"); // back in the world while the screen plays its outro: the crossbar must stay shut ...
            check(!host->in_crossbar(),"Returning from the set opened the crossbar before --menu-open");
            host->toggle();wait();      // ... until --menu-open 1 opens it, on the Call Skater row
            check(host->in_crossbar()&&host->selected_crossbar_item()=="SkateWith","Back from the set did not land on the Call Skater row");
            host->toggle();wait();
            // the limit: three called (LivingMan SkateWith slots) -> ID_CALL_SKATER_LIMIT_REACHED, the screen stays
            const auto& rows=host->skate_with_model().rows;std::vector<std::string> three;
            for(const auto& r:rows)if(!r.header&&r.enabled&&three.size()<3)three.push_back(r.recipe);
            if(three.size()==3){
                host->set_called_skaters(three);
                check(host->open_skate_with_over_set(first),"Call Skater did not reopen in the set");wait();
                host->input(assets::FeInput::down);wait();
                host->input(assets::FeInput::select);wait();
                check(host->in_skate_with()&&!host->skate_with_screen()->left(),"A with three called skaters must keep the screen (the limit popup)");
                check(std::any_of(host->skate_with_screen()->events.begin(),host->skate_with_screen()->events.end(),[](const std::string& e){return e.find("ID_CALL_SKATER_LIMIT_REACHED")!=std::string::npos;}),"The limit was not reported");
                host->input(assets::FeInput::select);wait(); // Continue closes the popup
                host->set_called_skaters({three[0]});
                host->input(assets::FeInput::up);wait();
                for(int k=0;k<64&&host->skate_with_model().highlight>=0&&host->skate_with_model().rows[static_cast<std::size_t>(host->skate_with_model().highlight)].recipe!=three[0];++k){host->input(assets::FeInput::up);wait();}
                host->input(assets::FeInput::select);wait();
                check(!host->in_skate_with()&&host->skate_with_screen()->left()&&host->skate_with_model().chosen>=0,"A on a called skater must still leave (827C5C50 keeps the slots)");
            }
            std::cout<<"CALL_SKATER_ROUTE ok\n";
        }
    }
    { // ==== My Parks ==== a question over the list (Delete): its answer gives the list back with the pad, and leaving the list leaves the menu
        auto host=viewer::host::PauseMenuHost::load({});check(bool(host),"My Parks frontend unavailable");
        const auto wait=[&]{for(int i=0;i<90;++i)host->update_for_test(.016);};
        if(!host->has_park_popup()||!host->open_screen("CommonBrowser"))std::cout<<"MY_PARKS SKIP: no browser or popup movie\n";
        else{
            int answer=-1;wait();
            host->show_park_popup("ID_MEMCARD_PROMPT_DELETE_SKATEPARK",{"ID_COMMON_NO","ID_COMMON_YES"},0,[&](int i){answer=i;});wait();
            host->input(assets::FeInput::select);wait();
            check(answer==0&&!host->in_crossbar(),"The answer did not give My Parks back");
            host->input(assets::FeInput::back);wait();
            check(host->in_crossbar(),"B did not leave My Parks for the pause menu");
            host->input(assets::FeInput::back);wait();wait();
            check(!host->active(),"My Parks stayed open under the question and keeps the game paused");
            std::cout<<"MY_PARKS_QUESTION ok\n";
        }
    }
    std::cout<<"PASS original freeskate options host\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
