#include "../../tools/deck_viewer/audio_region_data.hpp"
#include "../../viewer/src/world_ambience_assets.hpp"
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>
using namespace skate3::viewer::audio;
void check(bool value) {if(!value) throw std::runtime_error("audio region check failed");}
int main(int argc,char** argv) {
try {
    AudioRegionTile t;
    t.box={0,0,8,8}; t.keys={11,22,33,44};
    t.nodes={{{1,2,3,4,65535}},{{65535,0,0,0,0}},{{65535,0,0,0,1}},
             {{65535,0,0,0,2}},{{65535,0,0,0,3}}};
    check(t.key(0,0)==11); check(t.key(0,1)==22); check(t.key(1,0)==33);
    check(t.key(8,8)==44); check(!t.key(8.001f,0));
    AudioRegions r; auto empty=t;empty.nodes={{{65535,0,0,0,65535}}};
    r.tiles={empty,t};check(r.key(0,0)==11);
    r.tiles={t,empty};check(r.key(0,0)==11);
    auto cyclic=t;cyclic.nodes={{{0,0,0,0,0}}};check(!cyclic.key(0,0));
    auto bad=t;bad.nodes[0][0]=100;check(!bad.key(-1,-1));
    std::vector<std::uint8_t> truncated{'S','3','A','R','G','N','0','1',1,0,0,0};
    bool rejected=false;try{AudioRegions::from_bytes(truncated);}catch(...){rejected=true;}check(rejected);
    if(argc==2) { // the game's own data folder: the named places of a district
        const std::filesystem::path data=argv[1],cache="place_check";
        const auto places=AudioRegions::load(skate3::viewer::audio_region_data::ensure(data,"University",cache,std::cout).places/"University.s3argn");
        const skate3::assets::ChallengeDb db(data/"big"/"db.big");
        const auto name=[&](float x,float z) {const auto key=places.key(x,z);return key?skate3::viewer::audio_region_data::place_text(db,*key):std::string();};
        check(name(308.682f,-438.965f)=="ID_LOT_UN_07"); // "PCU Library", what the original shows there
        check(name(184.f,8.f)=="ID_LOT_UN_09"); check(name(-40.f,-24.f).empty());
        std::error_code ignored;std::filesystem::remove_all(cache,ignored);
    }
    if(argc>=3) {
        const auto regions=AudioRegions::load(argv[1]);
        if(argc==4) {
            const auto db=skate3::assets::load_attrib_database(argv[3]);
            const auto zones=load_world_ambience_zones(db,regions);
            for(const auto& [key,zone]:zones)
                std::printf("zone=%016llX bed=%s volume=%g fade_in=%g fade_out=%g\n",
                    static_cast<unsigned long long>(key),zone.stem.c_str(),zone.volume,zone.fade_in,zone.fade_out);
            check(!zones.empty());
            std::printf("resolved owned zones=%zu\n",zones.size());
        }
        std::ifstream vectors(argv[2]);check(bool(vectors));
        float x,z;std::string expected;unsigned count=0,nonempty=0;
        while(vectors>>x>>z>>expected) {
            const auto actual=regions.key(x,z);
            if(expected=="-") check(!actual);
            else { check(actual==std::stoull(expected,nullptr,16));++nonempty; }
            ++count;
        }
        check(vectors.eof() && count>0 && nonempty>0);
        std::printf("owned region vectors=%u nonempty=%u tiles=%zu passed\n",count,nonempty,regions.tiles.size());
    }
    std::puts("region boundary/tie/order/cycle/invalid-data checks passed");
    return 0;
} catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
