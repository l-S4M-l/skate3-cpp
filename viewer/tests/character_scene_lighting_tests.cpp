#include "../src/character_scene_lighting.hpp"
#include "../src/retail_world.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include <bit>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>

void check(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
// A big screen shows the frame before, whatever picture its material names; the lit sign beside it keeps its own (docs/rendering/WORLD_MATERIALS.md).
void check_big_screens(const char* big){
    skate3::assets::SkateMap map;map.textures.resize(2);map.materials.resize(3);
    for(unsigned i=0;i<3;++i){
        auto& m=map.materials[i];const auto picture=i<2?1u:2u;m.textures[0]=picture;
        auto& r=m.retail.emplace();r.shader=i==1?"incandescent.default":"incandescent.videoscreen";r.bindings={{"diffuse",picture,0,false,false}};
    }
    skate3::viewer::load_retail_world_materials(map,big,"cas");
    check(map.textures.size()==4&&map.textures[2].name=="__video_screen"&&map.textures[2].rgba.size()==1152u*640u*4u,"One live picture for all of a map's screens");
    const auto word=[&](unsigned material,unsigned index){std::uint32_t v;std::memcpy(&v,map.textures[3].rgba.data()+(material*96+index)*4,4);return v;};
    for(unsigned i=0;i<3;++i){
        const auto picture=i==1?1u:3u;
        check(map.materials[i].textures[0]==picture&&word(i,32)==picture,"The screens, and only they, show the live picture");
        check(map.materials[i].native_world_params==4&&word(i,24)==word(1,24)&&word(i,25)==8,"A screen runs the lit signs' program");
        check(std::bit_cast<float>(word(i,1))==(i==1?1.f:.25f),"A screen shines with a quarter of its picture's light");
    }
}
int main(int argc,char** argv){try{
    if(argc!=2)throw std::runtime_error("Expected owned big directory");
    skate3::assets::MaterialMap map;map.material="synthetic";map.kind=4;
    map.texture.width=1064;map.texture.height=1;map.texture.rgba.resize(1064*4);
    auto put=[&](unsigned word,std::uint32_t v){std::memcpy(map.texture.rgba.data()+word*4,&v,4);};
    put(8,0x53334e31);put(16,10);put(17,25);put(18,9);
    std::vector<skate3::assets::MaterialMap> maps{map};
    skate3::viewer::apply_character_scene_lighting(maps,argv[1],"cas",90.f);
    auto sample=[&](unsigned reg,unsigned lane){float v;std::memcpy(&v,maps[0].texture.rgba.data()+128+reg*16+lane*4,4);return v;};
    const float norm=std::sqrt(1.f+1.23f*1.23f+4.f);
    check(std::abs(sample(9,0)+1.f/norm)<1e-6f&&std::abs(sample(9,2)-2.f/norm)<1e-6f,"CAS sun is not in packed-room coordinates");
    const auto db=skate3::assets::load_attrib_database(std::filesystem::path(argv[1])/"db.big");
    const auto* loc=db.find_collection("render_locations","cas");check(loc,"No CAS location");
    const auto f=db.resolve_field(*loc,0xF45DFCAB6EC195CDull);check(f&&f->value&&f->value->array,"No CAS SH");
    float old[9][3]{};
    for(unsigned i=0;i<9;++i)for(unsigned c=0;c<3;++c){const auto b=f->value->array->items[i];const auto k=c*4;old[i][c]=std::bit_cast<float>(std::uint32_t(b[k])<<24|std::uint32_t(b[k+1])<<16|std::uint32_t(b[k+2])<<8|b[k+3]);}
    auto basis=[](float x,float y,float z){return std::array<float,9>{1,x,y,z,x*z,z*y,y*x,3*z*z-1,x*x-y*y};};
    for(const auto n:std::array<std::array<float,3>,5>{{{1,0,0},{0,1,0},{0,0,1},{.6f,.8f,0},{.36f,.48f,.8f}}}){
        const auto a=basis(n[0],n[1],n[2]),b=basis(n[2],n[1],-n[0]);
        for(unsigned c=0;c<3;++c){float before=0,after=0;for(unsigned i=0;i<9;++i){before+=a[i]*old[i][c];after+=b[i]*sample(24+i,c);}check(std::abs(before-after)<1e-6f,"SH changed irradiance under room rotation");}
    }
    const auto p=skate3::viewer::load_cas_room_placement(argv[1]);
    check(std::abs(p[0]+.05f)<1e-5f&&std::abs(p[2]+2.5f)<1e-6f&&p[3]==350.f,"Wrong standing room placement");
    const auto camera=skate3::viewer::load_cas_room_camera(argv[1]);
    check(std::abs(camera[0]+.4f)<1e-5f&&std::abs(camera[1]-.48f)<1e-6f&&std::abs(camera[2]-.5f)<1e-5f,"Wrong original Free Play eye");
    check(std::abs(camera[3]+4.f)<1e-5f&&camera[4]==6.5f&&camera[5]==-46.5f,"Wrong original Free Play target");
    check(std::abs(1.f/std::tan(camera[6]*3.14159265358979f/360.f)-90.f/33.f)<1e-6f,"Native CAS projection scale lost");
    maps[0]=map;std::fill(maps[0].texture.rgba.begin()+64,maps[0].texture.rgba.begin()+76,0);
    bool rejected=false;try{skate3::viewer::apply_character_scene_lighting(maps,argv[1],"cas",90.f);}catch(const std::runtime_error&){rejected=true;}
    check(rejected,"Missing binding metadata silently accepted");
    check_big_screens(argv[1]);
    std::cout<<"CAS native sun, SH rotation, placement and binding checks PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
