// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/entry.hpp"
#include <iostream>
#include <stdexcept>
using namespace skate3::missions;
void check(bool result,const char* message){if(!result)throw std::runtime_error(message);}
int main(){try{
    Catalog catalog;catalog.district="test";Mission a;a.id="a";a.district="test";a.signup_half_extent=3;a.start=std::array<float,16>{};a.start->at(12)=10;a.owned_objectives={0};a.objectives.push_back({"a","a","","return false",""});
    Mission b=a;b.id="b";b.start->at(12)=12;Mission missing=a;missing.id="unsupported";missing.owned_objectives.clear();
    catalog.missions={a,b,missing};EntryController entries(catalog);
    entries.update({0,0,0});check(!entries.open(),"signup outside entry box");
    entries.update({8,0,0});check(entries.selected()->id=="a","wrong nearest entry");check(entries.nearby().size()==1,"unsupported/outside entry listed");
    check(entries.open(),"failed to open confirmation");entries.update({100,0,0});check(entries.selected()->id=="a","confirmation selection changed underneath player");
    entries.decline();entries.update({11.5f,0,0});check(entries.selected()->id=="b","nearby entry selection did not refresh");check(!entries.accept(),"accept without confirmation");
    check(entries.open()&&entries.accept(),"accept flow failed");entries.update({0,0,0});check(entries.state()==EntryController::State::active&&entries.selected()->id=="b","active entry lost on movement");
    entries.leave();entries.update({10,3.01f,0});check(!entries.selected(),"entry ignores vertical extent");entries.update({10,3,0});check(entries.selected()&&entries.open(),"authored boundary excluded");
    entries.decline();entries.update({6.75f,-4.7f,3.25f});check(entries.selected(),"the skater's body reaches into the box");entries.update({6.7f,0,0});check(!entries.selected(),"his body is 0.58 m wide");
    entries.update({10,-4.8f,0});check(!entries.selected(),"his body is 1.74 m tall");
    entries.update({100,0,0});check(!entries.selected(),"stale entry after leave");
    {   // where a named place puts skater n (GetSpawnLocation 82910EB0), and which of the same-named places a challenge means
        const auto at=[](float x){std::array<float,16> m{};m[12]=x;return m;};
        const auto x=[&](const Mission& m,std::string_view name,int slot=0){const auto p=catalog.place(m,name,slot);return p?(*p)[12]:-1.f;};
        catalog.add_locator("Spot",{"hull",false,at(1),{}});catalog.add_locator("spot",{"TEST",true,at(2),{at(20),at(21)}});catalog.add_locator("spot",{"a",false,at(3),{}});
        check(x(a,"SPOT")==3&&x(b,"_spot")==20&&x(b,"spot",1)==21,"own, then the district's, slot by index");
        const auto past=catalog.place(b,"spot",3);check((*past)[12]==20&&(*past)[14]==-15,"past the slots: 5 m apart behind slot 0");
        Mission away=b;away.district="elsewhere";check(x(away,"spot")==1&&x(b,"nowhere")==-1,"another group's place last; an unknown name is none");
    }
    {   // an anywhere photo or film has no place: its page opens wherever the player is
        Catalog other;other.district="test";Mission photo=a;photo.id="photo";photo.district.clear();photo.start.reset();Mission lost=a;lost.id="lost";lost.start.reset();
        other.missions={photo,lost};EntryController anywhere(other);
        check(!anywhere.open("lost")&&anywhere.open("photo")&&anywhere.accept()&&anywhere.selected()->id=="photo","a challenge without a place");
    }
    std::cout<<"PASS: authored entry bounds, nearest selection, unsupported entries, confirmation lock, accept/decline/re-entry and vertical limits\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
