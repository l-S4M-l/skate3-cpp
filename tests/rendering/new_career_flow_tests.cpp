// SPDX-License-Identifier: GPL-3.0-only
// A new career's first start (viewer/examples/new_career_flow.hpp) through the game's own pages; the films are only named here.
#include "../../viewer/examples/pause_menu_host.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string_view>
using namespace skate3;
using assets::FeInput;
using Step=viewer::host::NewCareer::Step;
void check(bool v,const char* message){if(!v)throw std::runtime_error(message);}
int main(){try{
    viewer::host::PauseMenuOptions options;options.new_career=true;
    const auto host=viewer::host::PauseMenuHost::load(options);check(bool(host),"Original frontend missing");
    auto* flow=host->new_career_flow();check(flow!=nullptr,"The new career's pages were not built");
    auto& career=viewer::host::new_career();career.step=Step::welcome;
    const auto run=[&]{for(int i=0;i<125;++i)flow->update(.016);};
    const auto press=[&](FeInput in){flow->input(in);run();};
    const auto film=[&](std::string_view name){const char* now=flow->film();return now&&name==now;};
    const auto drawn=[&]{std::vector<render::UiVertex> v;std::vector<render::UiBatch> b;flow->render(v,b);return !v.empty();};

    run();check(flow->welcome().state()==0&&drawn(),"Welcome does not begin with the difficulty");
    press(FeInput::back);check(flow->welcome().state()==0,"B left the difficulty question");
    press(FeInput::select);check(flow->choosing_camera()&&drawn(),"The camera question does not follow");
    press(FeInput::right);press(FeInput::select);
    check(career.answers.difficulty==1&&career.answers.camera_height==1,"Normal and the high camera were not taken");

    check(film("intro_movie"),"The opening film does not follow");
    flow->film_time(4.);press(FeInput::select);check(!flow->prompt_shown(),"The skip prompt came before 5 s");
    flow->film_time(6.);press(FeInput::start);check(flow->prompt_shown(),"No skip prompt after 5 s");
    press(FeInput::start);check(!flow->take_film_skip(),"Start skipped the film");
    press(FeInput::back);check(!flow->prompt_shown()&&!flow->take_film_skip(),"B did not put the prompt away");
    press(FeInput::select);press(FeInput::select);check(flow->take_film_skip(),"A on the prompt did not skip the film");
    flow->film_over();run();check(flow->welcome().state()==10&&drawn(),"The new team page does not follow");

    press(FeInput::select);check(flow->keyboard().entering()&&drawn(),"The team's name is not asked");
    flow->keyboard().type('X');press(FeInput::select);check(career.answers.team_name=="New TeamX","The typed team name was not taken");
    check(career.step==Step::team_logo&&drawn(),"The logos do not follow");
    press(FeInput::right);check(!career.answers.team_logo,"Moving over a logo chose it");
    press(FeInput::select);check(career.answers.team_logo&&career.step==Step::member_photo&&!drawn(),"A did not choose the logo, or the first member's page did not wait for its photo");
    career.step=Step::first_member;run(); // (main.cpp's, once the set has taken it)
    {std::vector<render::UiVertex> v;std::vector<render::UiBatch> b;flow->render(v,b);
     check(std::any_of(v.begin(),v.end(),[&](const render::UiVertex& corner){return corner.texture==*host->portrait_slot();}),"The first member's page has no picture of the skater");}

    press(FeInput::down);press(FeInput::select);check(flow->keyboard().entering(),"The player's name is not asked");
    press(FeInput::back);check(career.step==Step::first_member&&!career.name_given,"B at the name did not go back to the page");
    using Key=assets::TextKey;
    press(FeInput::select);flow->keyboard().key({Key::Kind::select_all});flow->keyboard().key({Key::Kind::backspace});press(FeInput::select);
    check(flow->keyboard().entering()&&flow->keyboard().edit().text()=="The Legend"&&!career.name_given,"An empty name was not asked again");
    for(int i=0;i<9;++i)flow->keyboard().type('X');
    press(FeInput::select);
    check(career.answers.player_name=="The LegendXXXXXX"&&career.step==Step::presets&&drawn(),"The name's default, its 16 characters or the preset skaters are missing");
    press(FeInput::back);check(career.step==Step::first_member,"B did not leave the preset skaters");
    press(FeInput::down);press(FeInput::select);check(career.step==Step::presets,"The name was asked twice");
    press(FeInput::down);press(FeInput::select);press(FeInput::back);press(FeInput::select);
    check(career.step==Step::presets&&!career.preset,"The preset skater's question does not start on No");
    press(FeInput::select);press(FeInput::down);press(FeInput::select);
    check(career.preset&&*career.preset>0&&*career.preset<10&&!flow->film()&&flow->take_customize()&&film("coach_frank_intro"),"Yes did not take the preset skater, its photos and the film");

    flow->film_over();run();check(career.step==Step::coach_frank&&drawn(),"Coach Frank's question does not follow");
    press(FeInput::back);check(!flow->finished(),"B answered Coach Frank");
    press(FeInput::down);press(FeInput::select);check(flow->finished()&&!career.school,"No to Coach Frank was not taken");

    career.step=Step::first_member;run();
    flow->input(FeInput::select);check(!flow->take_customize()&&!flow->film(),"Create-A-Skater came before the page was gone");
    run();check(!flow->film()&&flow->take_customize()&&film("coach_frank_intro"),"Customize does not lead to Create-A-Skater and on");
    flow->film_over();run();press(FeInput::up);press(FeInput::select);check(flow->finished()&&career.school,"Yes to Coach Frank was not taken");

    // Edit Skaters: a card per signed teammate, and its menu works on the lit one. (Nothing is written: only teammates are changed, into these hooks.)
    auto* team=host->team_screen();check(team!=nullptr,"Edit Skaters was not built");
    int edited=-1,imported=-1,asked=0;std::pair<int,std::string> renamed;
    team->teammate_names=[]{return std::vector<std::string>{"Ann","Bob"};};
    team->nameless=[&]{++asked;};
    team->edit_skater=[&](int slot){edited=slot;};
    team->import_skater=[&](int slot){imported=slot;};
    team->name_teammate=[&](int teammate,const std::string& name){renamed={teammate,name};};
    const auto on_team=[&](std::initializer_list<FeInput> keys){for(const auto in:keys){team->input(in);for(int i=0;i<125;++i)team->update(.016);}};
    team->open();for(int i=0;i<125;++i)team->update(.016);
    check(team->ready()&&asked==(team->team_name().empty()?1:0),"Edit Skaters did not open");
    on_team({FeInput::left,FeInput::select});check(edited==2,"Left of the player is not the last teammate");
    on_team({FeInput::down,FeInput::select});check(host->typing()&&host->typing()->edit().text()=="Bob","Change Name does not offer the teammate's name");
    host->typing()->type('X');on_team({FeInput::select});check(renamed==std::pair<int,std::string>{2,"BobX"},"The teammate's new name was not taken");
    on_team({FeInput::down,FeInput::down,FeInput::select});check(imported==2,"Import Skater is not the teammate's"); // (a changed card's menu is on its first row)
    on_team({FeInput::right,FeInput::select});check(edited==0,"Right of the last teammate is not the player");
    team->close();

    // A reward or milestone page shows this challenge's numbers and texts, not the ones of the page before.
    const auto shown=[](auto* page,auto model,const char* field){
        check(page!=nullptr,"A reward page was not built");
        page->setup(std::move(model));page->open();for(int i=0;i<125;++i)page->update(.016);
        const auto* text=page->player()->root().find(field);check(text!=nullptr,"A reward page's text is missing");
        const auto words=text->text();
        page->close();for(int i=0;i<250&&page->is_open();++i)page->update(.016);
        check(!page->is_open(),"A reward page did not close");return words;};
    const auto next_milestone=[&](std::uint32_t sold){assets::RewardSummaryModel model;model.total_before=sold;model.owned_reward=7500;
        return shown(host->reward_summary(),std::move(model),"mHolder.main_mc.mBoardBar.boardsText.totalText");};
    const auto milestone=[&](const char* name){assets::MilestoneUnlockModel model;model.names={name};return shown(host->milestone_unlock(),std::move(model),"mContent.unlock_txt");};
    const auto has=[](const std::u16string& words,const char16_t* part){return words.find(part)!=std::u16string::npos;};
    check(has(next_milestone(0),u"15,000")&&has(next_milestone(15000),u"50,000"),"The second reward page shows the first one's milestone");
    {assets::RewardSummaryModel early;early.sales_count=false;auto* page=host->reward_summary();page->setup(early);page->open();for(int i=0;i<125;++i)page->update(.016);
        const auto* bar=page->player()->root().find("mHolder.main_mc.mBoardBar");check(bar&&!bar->visible(),"A reward page before the first Thrasher photo has a board sales bar");
        page->close();for(int i=0;i<250&&page->is_open();++i)page->update(.016);}
    check(has(milestone("#First"),u"First")&&has(milestone("#Second"),u"Second"),"The second milestone page shows the first one's text");

    bool missing=false;
    for(const auto* screen:flow->screens())for(const auto& s:screen->missing()){missing=true;std::cout<<"MISSING "<<s<<'\n';}
    check(!missing,"The pages ask natives nothing answers");
    std::cout<<"PASS a new career's pages\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
