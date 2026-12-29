// SPDX-License-Identifier: GPL-3.0-only
#include "../../viewer/examples/mission_host.hpp"
#include <set>
#include <iostream>
using namespace skate3;
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
using Piece=viewer::host::MissionWorldView::Piece;
void park_natives(viewer::host::MissionHost& host){
 // An item's id by its place in the list, -1 for none and for one of the other kind (825CD678 / 825CD738 / 825CD7F8).
 Piece piece,prop;piece.handle=7;prop.handle=8;prop.terrain=false;
 viewer::host::MissionWorldView view;view.in_dropper=true;view.held={piece,prop};view.highlighted={piece,piece,piece};host.set_world_view(view);
 const auto id=[&](const char* api,std::vector<missions::NativeValue> args){return std::get<double>(*host.native(api,args));};
 require(id("ObjectDropper.GetSelectedItemTerrainID",{})==7&&id("ObjectDropper.GetSelectedItemTerrainID",{1.})==-1&&id("ObjectDropper.GetSelectedItemObjectID",{1.})==8&&
  id("ObjectDropper.GetHighlightedItemTerrainID",{2.})==7&&id("ObjectDropper.GetHighlightedItemTerrainID",{3.})==-1,"Wrong editor item ids");
 // A prop under the skater (82DA6DB8): the line down crosses its box and the ground found there is the prop's, not the floor's.
 Piece box;box.lo={-1.f,0.f,-2.f};box.hi={1.f,1.f,2.f};box.bounded=true;
 using viewer::host::above_prop;
 require(above_prop(box,{0.f,2.f,0.f},{0.f,1.f,0.f}),"Over a prop");
 require(!above_prop(box,{0.f,2.f,0.f},{0.f,0.f,0.f}),"The floor under a prop's box is not the prop");
 require(!above_prop(box,{1.5f,2.f,0.f},{1.5f,1.f,0.f})&&!above_prop(box,{0.f,12.f,0.f},{0.f,1.f,0.f}),"Beside or far above a prop");
 box.axes={{{0.f,0.f,-1.f},{0.f,1.f,0.f},{1.f,0.f,0.f}}};
 require(above_prop(box,{1.5f,2.f,0.f},{1.5f,1.f,0.f}),"Over a turned prop");
 // A piece in a volume by its box, not by its origin.
 missions::Volume volume;volume.supported=true;volume.half={.5f,.5f,.5f};volume.axes={{{1.f,0.f,0.f},{0.f,1.f,0.f},{0.f,0.f,1.f}}};
 Piece ramp;ramp.lo={-1.f,0.f,-1.f};ramp.hi={1.f,1.f,1.f};ramp.at={1.2f,0.f,0.f};
 require(!viewer::host::piece_in_volume(volume,ramp),"A piece without bounds is its origin");
 ramp.bounded=true;require(viewer::host::piece_in_volume(volume,ramp),"A piece touching the volume");
 ramp.at={2.f,0.f,0.f};require(!viewer::host::piece_in_volume(volume,ramp),"A piece beside the volume");
}
int main(){try{
 const auto path=std::filesystem::path(SKATE3_MISSION_BUNDLE);const auto catalog=missions::Catalog::read(path);
 {
  viewer::host::MissionHost career_host(path,"","DIST_University");assets::ChallengeMapModel career_map;career_host.populate_map(career_map);
  require(career_map.super_categories.size()==2&&career_map.super_categories[0]==u"ID_MAP_FILTER_CHALLENGE_ACTIVE"&&career_map.super_categories[1]==u"ID_MAP_FILTER_LOCATION","New career must hide Completed until a genuine completion");
  viewer::host::MissionHost freeplay(path,"","DIST_University",false,true);assets::ChallengeMapModel travel;freeplay.populate_map(travel);
  require(travel.super_categories==std::vector<std::u16string>{u"ID_MAP_FILTER_LOCATION"}&&travel.listings.size()==1,"FreePlay must hide career-only listing tabs");
  // Every packed Locations group: the 7 base listings, plus each DLC pack's (prepare_district.py with private/mission-data/dlc).
  require(travel.items.size()==catalog.map_districts.size()&&catalog.map_districts.size()>=7,"FreePlay must retain authored location districts");
  assets::MissionEntryModel prompt;freeplay.step({295.f,74.f,-434.f},1);freeplay.fill(prompt);
  require(prompt.view==assets::MissionEntryModel::View::hidden,"FreePlay leaked career signup HUD");
  require(!freeplay.input(XINPUT_GAMEPAD_DPAD_UP,true,false,false),"FreePlay consumed career signup input");
  bool denied=false;try{freeplay.map_signup("ftl_univ_02");}catch(const std::exception&){denied=true;}require(denied,"FreePlay admitted a career challenge");
  const auto& destination=catalog.locations.front();require(freeplay.teleport_to(destination.id)==missions::Point{destination.transform[12],destination.transform[13],destination.transform[14]},"FreePlay location travel regressed");
 }
 viewer::host::MissionHost host(path,"film_univ_05","DIST_University",true);assets::ChallengeMapModel model;host.populate_map(model);park_natives(host);
 require(model.listings.size()==3,"Missing map categories");// Own the Spot (original filter: ChallengeType OwnTheSpot = 9): every packed spot with a start and a title (16 base, plus DLC spots).
 const auto spots=static_cast<std::size_t>(std::count_if(catalog.missions.begin(),catalog.missions.end(),[](const auto& m){return m.challenge_type==9u&&m.start&&!m.title.empty()&&m.id!="ots_ind_01";}));
 require(spots>=16&&model.listings[0].items[0].children.size()==spots,"Missing city career spots");require(model.listings[2].items.size()==catalog.map_districts.size()&&model.listings[2].items[0].text==u"Downtown District","Locations districts not in retail listing order (Downtown first, every group packed)");require(model.listings[2].items[2].text==u"University District","Missing district submenu");require(model.listings[2].items[2].children.size()==10,"Missing authored University map teleports");for(const auto& [index,count]:std::vector<std::pair<int,std::size_t>>{{0,14},{1,12},{3,1},{4,8},{5,2},{6,1}})require(model.listings[2].items[static_cast<std::size_t>(index)].children.size()==count,"Packed district location count differs from the retail tab (14/12/10/1/8/2/1)");
 std::set<std::u16string> titles;
 for(const auto& row:model.listings[0].items[0].children){require(titles.insert(row.text).second,"Duplicate spot destination");const auto* m=catalog.find(row.mission_id);require(m&&m->start,"Unresolved spot destination");require(!row.can_travel&&row.sign_up_label=="ID_CIC_PLAY_OTS","A spot is played, not travelled to");require(row.can_sign_up==((m->district=="DIST_University"||!host.district_map(m->district).empty())&&!m->owned_objectives.empty()),"Invented signup support");viewer::host::MissionHost district_host(path,row.mission_id,m->district,true);const auto point=district_host.teleport_to(row.mission_id);require(point[0]==(*m->start)[12]&&point[1]==(*m->start)[13]&&point[2]==(*m->start)[14],"Wrong spot locator");
  if(row.can_sign_up){district_host.map_signup(row.mission_id);require(district_host.modal()&&district_host.definition().id==row.mission_id,"Map signup opened wrong mission");district_host.input(0,true,false,false);require(!district_host.modal()&&district_host.definition().id==row.mission_id,"Map acceptance lost mission");}
 }
 const auto& locations=model.listings[2].items[2].children;
 require(locations.size()==catalog.locations.size(),"Map location dropped");
 require(std::is_sorted(locations.begin(),locations.end(),[](const auto& a,const auto& b){return a.text<b.text;}),"Location display order regressed");
 missions::CareerProgression career(catalog);
 require(career.available("ftl_univ_02")&&career.available("tut_sksc_01"),"Original starting activations missing");
 require(!career.available("photo_univ_08")&&!career.available("film_univ_05"),"Later opening challenges unlocked at startup");
 require(!career.complete("photo_univ_08"),"Locked challenge accepted completion");
 require(career.complete("ftl_univ_02")&&career.available("photo_univ_08")&&!career.available("film_univ_05"),"PCU completion activated wrong next mission");
 require(!career.complete("ftl_univ_02"),"Completion action fired twice");
 missions::CareerProgression restored(catalog);restored.restore(career.snapshot());
 require(restored.completed("ftl_univ_02")&&restored.available("photo_univ_08"),"Session restoration lost career progress");
 require(!restored.complete("ftl_univ_02"),"Restored session fired completion twice");
 require(restored.complete("photo_univ_08")&&restored.available("film_univ_05"),"Restored action state lost progression chain");

 require(career.complete("photo_univ_08")&&career.available("film_univ_05"),"Photo completion did not activate opening film");
 // Entering an empty/locked district is legal world travel, not mission admission.
 for(const auto& district:catalog.map_districts){
  viewer::host::MissionHost sandbox(path,"",district.world,false,true);
  assets::ChallengeMapModel sandbox_map;sandbox.populate_map(sandbox_map);
  require(sandbox_map.super_categories.size()==1,"Free Play district acquired career tabs");
  viewer::host::MissionHost resumed(path,"",district.world);
  require(!resumed.modal(),"Resumed district implicitly signed up a mission");
 }
 viewer::host::MissionHost new_career(path,"film_univ_05");assets::ChallengeMapModel opening;new_career.populate_map(opening);
 std::set<std::string> opening_ids;
 for(const auto& category:opening.listings[0].items)for(const auto& row:category.children)opening_ids.insert(row.mission_id);
 // The base career opens with ftl_univ_02 and tut_sksc_01; the DLC packs' starting graphs add their own worlds' openings.
 const std::set<std::string> base_worlds{"DIST_University","DIST_DownTown","DIST_Industrial","DIST_SkateSchool","DIST_MaloofMoneyCup","DIST_BlackBoxPark",
     "DIST_StartPark","DIST_MegaPark","DIST_DownTownSkatePark","DIST_IndustrialSkatePark"};
 std::set<std::string> base_opening;
 for(const auto& id:opening_ids){const auto* m=catalog.find(id);require(m!=nullptr,"Unknown opening challenge");if(base_worlds.contains(m->district))base_opening.insert(id);}
 require(base_opening==std::set<std::string>{"ftl_univ_02","tut_sksc_01"},"New career still exposes the content browser");
 require(new_career.definition().id=="ftl_univ_02","Locked inspection mission bypassed career spawn");
 bool rejected=false;try{new_career.map_signup("film_univ_05");}catch(const std::runtime_error&){rejected=true;}
 require(rejected,"Locked mission bypassed signup admission");
 // Classification must follow original source predicates, including tag exclusions.
 for(const auto& id:{"film_univ_03","photo_univ_07","film_univ_05","photo_univ_08"}){
  const auto* mission=catalog.find(id);require(mission,"Missing classification fixture");
  const bool pro=std::find(mission->map_tags.begin(),mission->map_tags.end(),"Pro")!=mission->map_tags.end();
  for(const auto& filter:catalog.map_filters){
   if(filter.id!="pro"&&filter.id!="gettingstarted"&&filter.id!="film"&&filter.id!="photo")continue;
   const auto result=missions::evaluate_map_filter(*mission,filter);
   require(result.error.empty()&&result.value.has_value(),"Original map filter failed");
   const bool expected=filter.id==(pro?"pro":"gettingstarted");
   require(*result.value==expected,"Pro/GettingStarted leaked into ordinary Film/Photo");
  }
 }
 for(const auto& location:catalog.locations){const auto point=host.teleport_to(location.id);require(point==missions::Point{location.transform[12],location.transform[13],location.transform[14]},"Wrong FE teleport locator");require(!host.modal(),"Teleport opened a challenge signup");}
 {// a walk-in teleporter's box that hangs over the ground, as the Mega Compound's first: his upper body is in it
  missions::Catalog one;one.format_version=21;auto& door=one.missions.emplace_back();door.id="tele_test";door.title="ID_TOP";door.district="DIST_University";
  missions::Volume box;box.id=9;box.supported=true;box.half={2.f,2.f,2.f};box.axes={{{1.f,0.f,0.f},{0.f,1.f,0.f},{0.f,0.f,1.f}}};door.volumes={box};door.teleport.emplace().volume=9;
  viewer::host::MissionHost door_host(std::move(one),{},"","DIST_University",true);assets::MissionEntryModel prompt;
  door_host.step({0.f,-3.f,0.f},1);door_host.fill(prompt);require(prompt.title=="ID_TOP","No prompt in a teleporter's box that his feet do not reach");
  door_host.step({0.f,-4.5f,0.f},2);door_host.fill(prompt);require(prompt.title.empty(),"A teleporter's prompt under its box");
 }
 std::cout<<"PASS: "<<spots<<" career spots, 10 University FE locations, original destinations and supported map signup/accept\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
