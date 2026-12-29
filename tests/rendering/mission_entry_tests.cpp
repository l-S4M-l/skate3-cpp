#include "../../viewer/examples/pause_menu_host.hpp"
#include <iostream>
#include <cmath>
#include "skate3/assets/apt_script.hpp"
#include <stdexcept>
using namespace skate3;
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(){try{
    viewer::host::PauseMenuOptions options;options.mission_entries=true;auto resources=viewer::host::PauseMenuHost::load(options);check(bool(resources),"Original frontend resources missing");
    auto* screen=resources->mission_entry_screen();check(screen!=nullptr,"entry screen unavailable");auto& model=resources->mission_entry_model();model.title="Mission Entry Test";model.description="A description long enough to wrap across multiple lines in the original text field so its following objective section must move down correctly.";model.objectives={"First objective test","Second objective test"};model.can_accept=true;
    const auto tick=[&]{for(int i=0;i<90;++i)screen->update(1./60.);};
    const auto contains=[&](std::u16string_view wanted){for(const auto& text:screen->visible_texts())if(text.find(wanted)!=std::u16string::npos)return true;return false;};
    model.view=assets::MissionEntryModel::View::nearby;tick();check(contains(u"Mission Entry Test"),"Nearby HUD title missing");
    auto* signup=screen->overlay_player()->root().find("mSignup.mOverlaySymbol.signup");
    auto* button=screen->overlay_player()->root().find("mSignup.mButtonItem");
    check(signup&&button,"Original signup text/button unavailable");
    check(signup->auto_size()=="center"&&signup->width()<150.f,"Signup ignores authored center autoSize and retains huge sample width");
    check(std::fabs(button->x()-(-4.f-signup->width()/2.f))<.01f,"D-pad icon detached from original signup text centering");
    const auto signup_text=signup->text();const float center=signup->x()+signup->width()/2.f;
    signup->set_text("#A substantially longer test prompt");
    check(std::fabs(signup->x()+signup->width()/2.f-center)<.01f,"Center autoSize moved the horizontal anchor");signup->set_text(signup_text);
    std::vector<render::UiVertex> prompt_vertices;std::vector<render::UiBatch> prompt_batches;screen->render(prompt_vertices,prompt_batches);
    const auto& fonts=signup->movie().fonts;const auto shadow_slot=fonts.at("Futura Shadow").atlas.slot,foreground_slot=fonts.at("Futura Std Medium").atlas.slot;
    bool black_shadow=false,sharp_foreground=false;
    for(const auto& v:prompt_vertices){if(v.texture==shadow_slot&&v.colour[0]==0.f&&v.colour[1]==0.f&&v.colour[2]==0.f)black_shadow=true;if(v.texture==foreground_slot&&v.colour[0]>.5f)sharp_foreground=true;}
    check(black_shadow&&sharp_foreground,"Futura Shadow lost native black and sharp foreground passes");
    {using Prompt=assets::MissionEntryModel::Prompt; // the prompt's other looks
        model.prompt=Prompt::own_the_spot;tick();check(contains(u"Activate Spot")&&contains(u"Mission Entry Test"),"An Own the Spot's prompt is wrong");
        model.prompt=Prompt::wait;tick();check(contains(u"Please Wait")&&contains(u"Mission Entry Test"),"The prompt of a sign-up that has to wait is wrong");
        model.prompt=Prompt::teleport;tick();check(contains(u"Mission Entry Test")&&!contains(u"Sign up")&&!contains(u"Please Wait"),"A teleport's prompt is wrong");
        model.prompt=Prompt::challenge;tick();check(contains(u"Sign up"),"The prompt does not say Sign up");}
    model.view=assets::MissionEntryModel::View::confirmation;tick();check(contains(u"Mission Entry Test"),"Poster title missing");check(contains(u"First objective test")&&contains(u"Second objective test"),"Original poster objective list not populated");check(!contains(u"Reward:"),"Unavailable reward label leaked into runtime");check(!contains(u"1234"),"Authored sample reward leaked into runtime");
    auto* poster=screen->poster_player();auto* description=poster->root().find("mContent.mChallengeInfo.mDescription");auto* objectives=poster->root().find("mContent.mChallengeInfo.mObjectives");
    check(description&&objectives,"Original layout clips missing");auto* text=description->child("labelText");
    check(text&&text->text_lines().size()>1&&text->text_max_scroll()>1,"Wrapped text reports only one line");
    check(objectives->y()>=description->y()+text->text_height(),"Objectives overlap the wrapped description");
    std::vector<render::UiVertex> vertices;std::vector<render::UiBatch> batches;screen->render(vertices,batches);check(vertices.size()>100&&!batches.empty(),"Original poster geometry empty");
    model.view=assets::MissionEntryModel::View::nearby;tick();check(contains(u"Mission Entry Test"),"Decline did not return to signup prompt");
    model.view=assets::MissionEntryModel::View::confirmation;tick();check(contains(u"Second objective test"),"Reopening poster lost data");
    const auto key=[&](std::string_view name){model.pick_key=resources->apt_key(name);screen->update(1./60.);model.pick_key=0;tick();};
    { // ==== career story ==== a team challenge's poster: its menu, and the teammate chooser it opens
        model.team_challenge=model.pick_teammates=true;model.teammate_slots=2;model.team_name="Test Team";model.teammates={"Zed One","Zed Two","Zed Three"};
        model.view=assets::MissionEntryModel::View::nearby;tick();model.view=assets::MissionEntryModel::View::confirmation;tick();
        check(contains(u"Zed One")&&contains(u"Zed Two")&&!contains(u"Zed Three"),"The poster does not name the first two teammates");
        key("AptDown");check(model.menu_option==1,"Down does not reach Pick Teammates");
        model.picking=true;tick();check(contains(u"Test Team")&&contains(u"Zed Three"),"The chooser does not list the team");
        key("AptNext");check(model.picks==std::vector<int>{0},"A does not take the first teammate");
        key("AptNext");check(model.picks==std::vector<int>({0,1}),"A second A does not take the next teammate");
        model.picks={2,0};model.picking=false;tick();check(contains(u"Zed Three")&&contains(u"Zed One")&&!contains(u"Zed Two"),"The poster does not name the chosen teammates");
        key("AptPrevious");check(model.menu_option==0,"The menu is not on Start Challenge after the choice");
        model.team_challenge=model.pick_teammates=false;model.teammate_slots=0;model.teammates.clear();model.picks.clear();
    }
    { // ==== career story ==== an Own the Lot's sign: the list of its games, the poster of the one picked, the list again
        const decltype(model.lot_games) games{{"ID_CHALLENGE_TYPE_ACCUMULATION",2},{"#Game One",1},{"ID_CHALLENGE_TYPE_GROUPTRICKLIST",2},{"#Game Two",0}};
        model.lot_games=games;model.view=assets::MissionEntryModel::View::nearby;tick();model.view=assets::MissionEntryModel::View::confirmation;tick();
        check(contains(u"Accumulation")&&contains(u"Game One")&&contains(u"Trick List")&&contains(u"Game Two")&&!contains(u"First objective test"),"The lot's list does not show its games");
        check(model.lot_row==1,"The list does not begin on its first game");
        key("AptDown");check(model.lot_row==3,"Down does not go past the heading");
        key("AptDown");check(model.lot_row==3,"The list goes on after its last game");
        key("AptUp");check(model.lot_row==1,"Up does not go back past the heading");
        key("AptUp");check(model.lot_row==1,"The list stands on a heading");
        model.lot_games.clear();tick();check(contains(u"First objective test")&&!contains(u"Game One"),"The picked game has no poster of its own");
        model.lot_games=games;tick();check(contains(u"Game One")&&!contains(u"First objective test")&&model.lot_row==1,"The list does not come back");
        model.lot_games.clear();
    }
    model.view=assets::MissionEntryModel::View::hidden;tick();vertices.clear();batches.clear();screen->render(vertices,batches);check(vertices.empty(),"Accepted poster did not finish its authored outro");
    auto& map_model=resources->mission_map_model();assets::ChallengeMapModel::Item row;row.text=u"First map mission";row.mission_id="first";row.can_sign_up=true;row.description=u"Map description test";row.objectives={u"Map objective test"};map_model.items.push_back(row);
    row.text=u"Second map mission";row.mission_id="second";row.description=u"Second map description";map_model.items.push_back(row);map_model.super_categories={u"ID_CHALLENGE_MAP_ACTIVE_CHALLENGES"};
    map_model.super_categories.push_back(u"ID_MAP_OWN_THE_SPOT");map_model.listings.resize(2);map_model.listings[0].items=map_model.items;
    auto spot=row;spot.text=u"Spot test";spot.mission_id="spot";map_model.listings[1].items={spot};
    auto* map=resources->mission_map_screen();check(map!=nullptr,"Original map screen missing");map->open();
    bool visible_during_intro=false;
    for(int fade_tick=0;fade_tick<30;++fade_tick){
        const auto& root=map->player()->root();const auto& frames=root.movie().asset->characters[0]->frames;
        std::uint32_t expected=255;
        for(std::size_t f=0;f<=root.current_frame();++f)for(const auto& c:frames[f].controls)if(c.kind==assets::AptControl::Kind::place&&c.placement.depth==3&&(c.placement.flags&8))expected=c.placement.colour_scale>>24;
        auto* image=map->player()->root().find("mDefaultMapImage");check(image&&std::fabs(image->alpha()-expected*100.f/255.f)<.001f,"Map fade differs from original alpha keyframe");
        std::vector<render::UiVertex> fade_vertices;std::vector<render::UiBatch> fade_batches;map->render(fade_vertices,fade_batches);
        if(!map->ready()&&image->alpha()>0&&image->alpha()<100&&!fade_vertices.empty())visible_during_intro=true;
        map->update(map->player()->milliseconds_per_frame()/1000.);
    }
    check(visible_during_intro,"Map intro hidden instead of playing authored fade");
    auto* footer_text=map->player()->root().find("mcStuffPanel.mButtons.mText0");
    auto* footer_button=map->player()->root().find("mcStuffPanel.mButtons.mButton0");
    check(footer_text&&footer_button,"Original footer clips missing");
    check(std::abs(footer_text->y()+footer_text->text_height()/2.f+4.f-footer_button->y())<.01f,"Footer labels lost authored vertical centering");
    { // Independent native getter contract: font Ascent, not LineHeight or row count.
        const auto saved=footer_text->text();const float one_line=footer_text->text_height();
        footer_text->set_text("#one\ntwo");
        check(one_line>0.f&&std::abs(footer_text->text_height()-one_line)<.001f,"Native ascent textHeight incorrectly includes wrapped line advances");
        footer_text->set_text(saved);
    }
    const auto saved_footer=footer_text->text();footer_text->set_text("#");
    check(footer_text->text().empty()&&footer_text->text_height()>0,"Literal blank lost native one-line metrics");
    footer_text->set_text("");check(footer_text->text_height()==0,"Empty text inherited literal blank metrics");footer_text->set_text(saved_footer);
    const auto map_tick=[&]{for(int i=0;i<90;++i)map->update(1./60.);};map_tick();check(map->ready(),"Map intro incomplete");
    map->input(assets::FeInput::down);map_tick();
    check(map_model.selected==1,"Map highlight did not select next mission");
    map->input(assets::FeInput::select);map_tick();check(map->showing_details(),"Map mission details did not open");
    auto* map_info=map->player()->root().find("mcChallengeInfo");check(map_info&&map_info->visible(),"Map details clip hidden");
    auto* map_desc=map_info->find("mDescription.labelText");check(map_desc&&map_desc->text()==u"Second map description","Map details use stale/wrong mission text");
    check(map_info->find("mObjectives.mOwnedObjectives.mObjective0.labelText")->text()==u"Map objective test","Map original objective rows unbound");
    map->input(assets::FeInput::back);map_tick();check(!map->showing_details()&&map_model.teleport_request.empty(),"Back did not return to mission listing");
    map->input(assets::FeInput::select);map_tick();map->input(assets::FeInput::select);check(map_model.signup_request&&map_model.teleport_request=="second","Sign up is not the first row or did not select its mission");
    map_model.teleport_request.clear();map->input(assets::FeInput::down);map_tick();map->input(assets::FeInput::select);check(!map_model.signup_request&&map_model.teleport_request=="second","Teleport did not request selected mission");
    map_model.teleport_request.clear();map->input(assets::FeInput::back);map_tick();
    { // ==== career story ==== "Pick Teammates": A takes one, B gives it back, two of three fill the places and the details name them
        auto& team=map_model.items[1];team.teammate_slots=2;team.pick_teammates=true;map_model.team_name="Test Team";map_model.teammates={"Zed One","Zed Two","Zed Three"};
        const auto press=[&](assets::FeInput in){map->input(in);map_tick();};
        const auto named=[&](int place){auto* name=map_info->find("mCompetitors.mCompetitor"+std::to_string(place)+".labelText");return name?name->text():std::u16string{};};
        press(assets::FeInput::select);check(named(0)==u"Zed One"&&named(1)==u"Zed Two","The details do not name the first two teammates");
        press(assets::FeInput::down);press(assets::FeInput::down);press(assets::FeInput::select);
        auto* chooser=map->player()->root().find("mPick_teammate");check(chooser&&chooser->visible()&&!map_info->visible()&&map_model.teleport_request.empty(),"Pick Teammates did not open the chooser");
        press(assets::FeInput::select);press(assets::FeInput::back);press(assets::FeInput::select);check(map_model.team_picks.empty()&&chooser->visible(),"The chooser left before both places were filled");
        press(assets::FeInput::select);check(map_info->visible()&&!chooser->visible()&&map_model.team_pick_id=="second"&&map_model.team_picks==std::vector<int>({1,2}),"The chosen teammates were not kept");
        check(named(0)==u"Zed Two"&&named(1)==u"Zed Three","The details do not name the chosen teammates");
        map_model.teammates.pop_back();map_model.teammates.pop_back(); // one teammate is not enough: only Teleport is left
        press(assets::FeInput::back);press(assets::FeInput::select);check(map_model.team_picks.empty(),"Opening the details again kept the old choice");
        map->input(assets::FeInput::select);check(!map_model.signup_request&&map_model.teleport_request=="second","A team challenge started without enough teammates");
        map_model.teleport_request.clear();press(assets::FeInput::back);
        map_model.items[1].teammate_slots=0;map_model.items[1].pick_teammates=false;map_model.teammates.clear();
    }
    map->input(assets::FeInput::tab_next);map_tick();check(map_model.super_category==1&&map_model.items.size()==1&&map_model.items[0].mission_id=="spot","Spot tab did not filter listings");
    map->input(assets::FeInput::select);map_tick();map->input(assets::FeInput::select);check(map_model.teleport_request=="spot","Spot travel uses wrong mission ID");
    map->input(assets::FeInput::tab_previous);map_tick();check(map_model.super_category==0&&map_model.selected==1,"Returning tab lost mission selection");
    map->close();map_tick();assets::ChallengeMapModel::Item category;category.text=u"ID_MAP_FILTER_CHALLENGETYPES_OTS";category.helper=u"ID_MAP_HELPER_CHALLENGE_OTS";category.children=map_model.listings[0].items;
    map_model.listings[0].items={category};map_model.items={category};map_model.selected=0;map_model.super_category=0;map->open();map_tick();
    map->input(assets::FeInput::select);map_tick();check(map_model.sub_listing&&map_model.items.size()==2,"Own the Spot category did not open its listing");
    map->input(assets::FeInput::back);map_tick();check(!map_model.sub_listing&&map_model.items.size()==1&&!map_model.items[0].children.empty(),"Back did not restore challenge category");
    { // ==== career story ==== a list in two groups: it opens under the first heading, up and down pass over the second, "(n)" counts neither
        const auto shows=[&](std::u16string_view wanted){bool found=false;const auto look=[&](const auto& self,const assets::AptInstance& clip)->void{if(!clip.visible())return;if(clip.is_text()&&clip.text().find(wanted)!=std::u16string::npos)found=true;clip.for_each_child([&](const assets::AptInstance& child){self(self,child);});};look(look,map->player()->root());return found;};
        const auto press=[&](assets::FeInput in){map->input(in);map_tick();};
        auto& rows=map_model.items[0].children;
        for(const char16_t* group:{u"#Zed Group Two",u"#Zed Group One"}){assets::ChallengeMapModel::Item heading;heading.header=true;heading.selectable=false;heading.text=group;rows.insert(rows.begin()+(rows.size()==2),heading);}
        map->close();map_tick();map->open();map_tick();check(shows(u"(2)")&&!shows(u"(4)"),"A list counts its headings");
        press(assets::FeInput::select);check(map_model.items.size()==4&&map_model.selected==1&&shows(u"Zed Group One")&&shows(u"Zed Group Two"),"A list with headings does not open on its first row");
        press(assets::FeInput::down);check(map_model.selected==3,"Down does not pass over a heading");
        press(assets::FeInput::up);check(map_model.selected==1,"Up does not pass over a heading");
        press(assets::FeInput::back);
    }
    for(const auto& warning:screen->warnings())std::cout<<"ENTRY_UI "<<warning<<'\n';
    std::cout<<"PASS: original signup text layout; map listing/navigation/details/objectives/back/teleport; signup decline/reopen/outro\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
