#include "skate3/deck_lab.hpp"
#include <bit>
#include <cmath>
#include <fstream>
#include <iostream>
using namespace skate3;
using namespace skate3::research;
float f(std::uint32_t w){return std::bit_cast<float>(w);}
int main(int argc,char** argv){
    try{
        if(argc<3){std::cerr<<"Usage: skate3_deck_lab PROFILE MAP|--flat [TICKS] [CSV]\n";return 2;}
        auto profile=read_deck_profile(argv[1]);CollisionAsset asset;
        if(std::string(argv[2])=="--flat"){
            asset.name="analytic floor";Triangle a;a.points={Vec3{-100,0,-100},Vec3{0,0,100},Vec3{100,0,-100}};a.one_sided=true;a.has_edges=true;a.edges={0x20,0x20,0x20};asset.triangles={a};
        }else asset=load_collision_asset(argv[2]);
        const Vec3 spawn=asset.spawn;CollisionWorld world(std::move(asset));DeckLab lab(profile),replay(profile);
        const Vec3 start{spawn.x,spawn.y+1,spawn.z};lab.reset(start,{2,0,0});replay.reset(start,{2,0,0});
        const unsigned ticks=argc>3?static_cast<unsigned>(std::stoul(argv[3])):600;std::ofstream csv;if(argc>4){csv.open(argv[4]);csv<<"tick,x,y,z,vx,vy,vz,contacts\n";}
        std::uint64_t contact_ticks=0;float half_y=0;
        for(unsigned i=0;i<ticks;++i){lab.tick(world);replay.tick(world);if(lab.body()!=replay.body())throw std::runtime_error("Repeated fixed steps differ");const auto& w=lab.body();contact_ticks+=lab.contacts()!=0;if(i+1==ticks/2)half_y=f(w[5]);
            if(csv)csv<<i+1<<','<<f(w[4])<<','<<f(w[5])<<','<<f(w[6])<<','<<f(w[8])<<','<<f(w[9])<<','<<f(w[10])<<','<<lab.contacts()<<'\n';
        }
        const auto& w=lab.body();std::cout<<"DECK_LAB ticks="<<ticks<<" children="<<profile.children.size()<<" contact_ticks="<<contact_ticks<<" position="<<f(w[4])<<','<<f(w[5])<<','<<f(w[6])<<" velocity="<<f(w[8])<<','<<f(w[9])<<','<<f(w[10])<<" deterministic=yes [candidate; not Xbox capture]\n";
        // Smoke check only (host thresholds, not recovered values). Body update applies
        // gravity after the contact reaction, so a resting body reports vy ~ -g*dt;
        // rest is judged by bounded height without drift over the second half.
        if(std::string(argv[2])=="--flat"&&ticks>=300&&(f(w[5])<-.1f||f(w[5])>.2f||std::abs(f(w[5])-half_y)>.01f||!contact_ticks))throw std::runtime_error("Deck did not come to rest on analytic floor");
        lab.reset(start);lab.tick(world); // a respawn starts ticks() over; what counts turns over a whole session needs total_ticks()
        if(lab.ticks()!=1||lab.total_ticks()!=ticks+1u)throw std::runtime_error("total_ticks started over at a reset");
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
