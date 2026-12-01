#include "character_scene_lighting.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include <bit>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace skate3::viewer {
namespace {
float be(std::span<const std::uint8_t> b,std::size_t i){if(i+4>b.size())throw std::runtime_error("Short scene light attribute");return std::bit_cast<float>(std::uint32_t(b[i])<<24|std::uint32_t(b[i+1])<<16|std::uint32_t(b[i+2])<<8|b[i+3]);}
}
std::array<float,4> load_cas_room_placement(const std::filesystem::path& big){
    const auto db_shared = assets::shared_attrib_database(big/"db.big"); const auto& db = *db_shared;
    const auto* body=db.find_collection("cac_body","standing");if(!body)throw std::runtime_error("Missing CAS standing body state");
    const auto p=db.resolve_field(*body,0x6D2BEA1EFEA33425ull),angle=db.resolve_field(*body,0x4591287983616615ull);
    if(!p||!p->value||!angle||!angle->value)throw std::runtime_error("Missing authored CAS placement");
    const float x=be(p->value->raw,0),y=be(p->value->raw,4),z=be(p->value->raw,8);
    // Same origin/yaw conversion as tools/cas/pack_createskater.py. VLT body
    // position Y is relative to the set floor, not its source model's Y=200.
    const std::array<float,4> result{z+7.f,y,-(x+3.5f),angle->value->as_float()+90.f};
    std::cout<<"CAS_ROOM_PLACEMENT authored standing: "<<result[0]<<','<<result[1]<<','<<result[2]<<" yaw="<<result[3]<<'\n';
    return result;
}
std::array<float,7> load_cas_room_camera(const std::filesystem::path& big){
    const auto db_shared = assets::shared_attrib_database(big/"db.big"); const auto& db = *db_shared;
    const auto* camera=db.find_collection("cac_camera","freeskate");if(!camera)throw std::runtime_error("Missing Free Play CAS camera");
    const auto p=db.resolve_field(*camera,0xF323B5D55CA55A89ull),t=db.resolve_field(*camera,0xF0FC2B540F11109Eull),f=db.resolve_field(*camera,0xEFB7F7EF35801C19ull);
    if(!p||!t||!f||!p->value||!t->value||!f->value)throw std::runtime_error("Missing authored CAS camera fields");
    const auto convert=[&](const auto& v){return std::array<float,3>{be(v.raw,8)+7.f,be(v.raw,4),-(be(v.raw,0)+3.5f)};};
    const auto eye=convert(*p->value),target=convert(*t->value);const float native_fov=f->value->as_float();
    // RECOVERED 827FFDD0..D8 + 82802BDC..C84: matrix yy=-1/(radians*2/pi),
    // xx=1/((radians*2/pi)*16/9). Express the same scale through the host tan lens.
    if(!(native_fov>0.f&&native_fov<180.f))throw std::runtime_error("Invalid CAS camera projection");
    const float equivalent=2.f*std::atan(native_fov/90.f)*180.f/3.14159265358979f;
    std::cout<<"CAS_ROOM_CAMERA freeskate source FOV="<<native_fov<<" equivalent host FOV="<<equivalent<<'\n';
    return {eye[0],eye[1],eye[2],target[0],target[1],target[2],equivalent};
}
void apply_character_scene_lighting(std::vector<assets::MaterialMap>& maps,const std::filesystem::path& big,std::string_view location,float yaw){
    const auto db_shared = assets::shared_attrib_database(big/"db.big"); const auto& db = *db_shared;
    const auto* loc=db.find_collection("render_locations",location);if(!loc)throw std::runtime_error("Missing character render location");
    const auto ambient=db.resolve_field(*loc,0xF45DFCAB6EC195CDull),sun_field=db.resolve_field(*loc,"sun_position");
    if(!ambient||!ambient->value||!ambient->value->array||ambient->value->array->items.size()!=9||!sun_field||!sun_field->value)throw std::runtime_error("Missing character scene lighting");
    std::array<std::array<float,4>,9> sh{};
    for(unsigned i=0;i<9;++i)for(unsigned c=0;c<3;++c)sh[i][c]=be(ambient->value->array->items[i],c*4);
    const float angle=yaw*3.14159265358979f/180.f,co=std::cos(angle),si=std::sin(angle);
    const float R[3][3]{{co,0,si},{0,1,0},{-si,0,co}};
    // Rotate the native nine-term quadratic irradiance polynomial with the set.
    // Basis: 1,x,y,z,xz,zy,yx,3z*z-1,x*x-y*y (native PS / reference common shader).
    auto rotated=sh;
    for(unsigned c=0;c<3;++c){
        const float linear[3]{sh[1][c],sh[2][c],sh[3][c]};float l[3]{},q[3][3]{};
        const float Q[3][3]{{sh[8][c],sh[6][c]*.5f,sh[4][c]*.5f},{sh[6][c]*.5f,-sh[8][c],sh[5][c]*.5f},{sh[4][c]*.5f,sh[5][c]*.5f,3*sh[7][c]}};
        for(unsigned i=0;i<3;++i){for(unsigned j=0;j<3;++j)l[i]+=R[i][j]*linear[j];
            for(unsigned j=0;j<3;++j)for(unsigned a=0;a<3;++a)for(unsigned b=0;b<3;++b)q[i][j]+=R[i][a]*Q[a][b]*R[j][b];}
        for(unsigned i=0;i<3;++i)rotated[1+i][c]=l[i];
        rotated[4][c]=2*q[0][2];rotated[5][c]=2*q[2][1];rotated[6][c]=2*q[1][0];
        rotated[7][c]=(2*q[2][2]-q[0][0]-q[1][1])/6;rotated[8][c]=(q[0][0]-q[1][1])*.5f;
    }
    std::array<float,4> sun{be(sun_field->value->raw,0),be(sun_field->value->raw,4),be(sun_field->value->raw,8),0};
    const float x=sun[0],z=sun[2];sun[0]=co*x+si*z;sun[2]=-si*x+co*z;
    const float norm=std::sqrt(sun[0]*sun[0]+sun[1]*sun[1]+sun[2]*sun[2]);if(!(norm>0))throw std::runtime_error("Invalid character sun");for(unsigned c=0;c<3;++c)sun[c]/=norm;
    unsigned patched=0;
    for(auto& map:maps)if(map.kind==4){
        auto& bytes=map.texture.rgba;auto word=[&](unsigned i){if(i*4+4>bytes.size())throw std::runtime_error("Short character bank");std::uint32_t v;std::memcpy(&v,bytes.data()+i*4,4);return v;};
        if(word(8)!=0x53334e31u)throw std::runtime_error("Unknown character bank schema");
        const auto light=word(16),ambient_index=word(17),count=word(18);
        if(!light)throw std::runtime_error("Character bank lacks scene bindings; run tools/cas/upgrade_scene_bindings.py");
        auto put=[&](unsigned reg,const std::array<float,4>& v){if(reg>=256||128+reg*16+16>bytes.size())throw std::runtime_error("Scene binding outside character bank");std::memcpy(bytes.data()+128+reg*16,v.data(),16);};
        put(light-1,sun);
        if(ambient_index){if(count!=9)throw std::runtime_error("Unexpected SH count");for(unsigned i=0;i<9;++i)put(ambient_index-1+i,rotated[i]);}
        ++patched;
    }
    std::cout<<"CHARACTER_SCENE_LIGHTING "<<location<<" banks="<<patched<<" authored SH + sun, set yaw="<<yaw<<'\n';
}
}
