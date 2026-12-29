#include "retail_world.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/viewer/scene_sun.hpp"
#include "skate3/assets/skater_model.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/world_frames.hpp"
#include "skate3/assets/cas_parts.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/park_models.hpp"
#include <algorithm>
#include <cstdlib>
#include <string_view>
#include <cctype>
#include <bit>
#include <cmath>
#include <iostream>
#include <fstream>
#include <map>
#include <mutex>
#include <chrono>
#include <set>
#include <stdexcept>

namespace skate3::viewer {
namespace {
std::uint32_t program_id(std::string_view name){std::uint32_t h=2166136261u;for(unsigned char c:name)h=(h^c)*16777619u;return h;}
float be_float(std::span<const std::uint8_t> s,std::size_t i){
    if(i+4>s.size())throw std::runtime_error("world: short attribute");
    return std::bit_cast<float>(std::uint32_t(s[i])<<24|std::uint32_t(s[i+1])<<16|std::uint32_t(s[i+2])<<8|s[i+3]);
}
const assets::AttribValue& field(const assets::AttribDatabase& db,const assets::AttribCollection& c,std::string_view key){
    const auto f=db.resolve_field(c,key);if(!f||!f->value)throw std::runtime_error("world: missing attribute "+std::string(key));return *f->value;
}
std::string lower(std::string s){for(auto& c:s)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return s;}

// ==== skate.Park pieces ==== the world's projected lightmap (research/PARK_TEMPLATES.md 5, docs/rendering/WORLD_MATERIALS.md).
// RECOVERED (TU3): world load state 1 (828A21A0) calls TheProjectedLightMapManager (828110D0) -> sub_8280FDC0(world key): the world
// collection (class BC69C54E6E102D88) field AA9212BDE5A603B4 names the texture "data\content/textures/<name>.rx2" ("<name>.Texture"),
// fields A3845713F3CC3AE8, 3B8116674904A528, 81A067E9478EC244, 1101273D0D2882B5 are a2, a3, a4, a5 of sub_828101C0, which writes the two
// rows of g_skateparkProjectedTransform (graphics + 279840) from g_vLightDir (graphics + 0x44340):
//   row0 = (0, (1/l.y) (l.z / |a5 - a4|), 1 / (a5 - a4), -(a4 / (a5 - a4)))
//   row1 = (1 / (a3 - a2), (1/l.y) (l.x (-1 / |a3 - a2|)), 0, -(a2 / (a3 - a2)))
// (constants 0.0 at 82165A10, 1.0 at 8231A844, -1.0 at 8216DEE0; 1/l.y is vrefp + two Newton steps there, a division here: HOST float).
// The park VS publish (dot(row0, p), dot(row1, p)) and the PS sample skateparkProjectedLightmap there. The fields are authored on
// dist_megapark / dist_startpark / dist_downtownpark / dist_industrialpark (db.big) and the DLC parks' vaults; every world variant
// of one stream inherits the same values (checked on the exported data), so the port keys them by the map's stream.
struct ParkLightmap{std::string name;std::array<float,4> bounds{};}; // bounds = a2, a3, a4, a5
// The first collection in the chain (child first) that holds the field; a missing parent ends the walk (a DLC world's
// default_skateparks parent lives in db.big, not in the pack's vault).
const assets::AttribValue* chain_field(const assets::AttribDatabase& db,const assets::AttribCollection* c,std::uint64_t key){
    for(int depth=0;c&&depth<64;++depth){
        if(const auto* v=c->own(key))return v;
        if(!c->parent)break;
        c=db.find_collection(c->class_key,c->parent);
    }
    return nullptr;
}
std::optional<ParkLightmap> park_lightmap_in(const assets::AttribDatabase& db,std::string_view map_name){
    constexpr std::uint64_t world_class=0xBC69C54E6E102D88ull,stream_field=0x2A655E8A29C1F642ull,texture_field=0xAA9212BDE5A603B4ull;
    constexpr std::uint64_t bound_fields[4]{0xA3845713F3CC3AE8ull,0x3B8116674904A528ull,0x81A067E9478EC244ull,0x1101273D0D2882B5ull};
    const auto want="dist_"+lower(std::string(map_name));
    std::optional<ParkLightmap> found;
    for(const auto& c:db.collections()){
        if(c.class_key!=world_class)continue;
        const auto* stream=chain_field(db,&c,stream_field);
        if(!stream||!stream->is_text()||lower(stream->text())!=want)continue;
        const auto* texture=chain_field(db,&c,texture_field);
        if(!texture||!texture->is_text()||texture->text().empty())continue;
        ParkLightmap p;p.name=texture->text();
        bool complete=true;
        for(unsigned k=0;k<4;++k){const auto* b=chain_field(db,&c,bound_fields[k]);if(!b){complete=false;break;}p.bounds[k]=b->as_float();}
        if(!complete)continue;
        if(!found)found=p;
        else if(found->name!=p.name||found->bounds!=p.bounds)
            std::cout<<"NATIVE_PARK projected lightmap differs between world variants of "<<want<<" ("<<found->name<<" / "<<p.name<<"); the first is used\n";
    }
    return found;
}
}
// Volume addressing ported from Skate2 render_postfx_math::cube_texel_index.
assets::SkateTexture load_retail_colour_lut(const std::filesystem::path& big,std::string_view location,bool allow_shipped_candidate){
    const auto db_shared = assets::shared_attrib_database(big/"db.big"); const auto& db = *db_shared;
    const auto* loc=db.find_collection("render_locations",location);if(!loc)throw std::runtime_error("grade: missing location");
    const auto ref=field(db,*loc,"colour_cube").refspec();const auto* cube=db.find_collection(ref.class_key,ref.key);
    if(!cube)throw std::runtime_error("grade: unresolved colour cube");const auto raw_name=db.resolve_field(*cube,0xBE88128A30BE926Eull);
    if(!raw_name||!raw_name->value)throw std::runtime_error("grade: missing cube filename");const auto name=raw_name->value->text();
    std::vector<std::uint8_t> bytes;
    for(const char* archive:{"miscboot.big","miscload.big","scene.big"}){assets::BigArchive a(big/archive);if(const auto* e=a.find("data/colourcubes/"+name)){bytes=a.read(*e);break;}}
    std::string selected=name;
    if(bytes.empty()&&allow_shipped_candidate){
        // The database retains a legacy financial cube that is not shipped here.
        // Expose the unique shipped S3 cube as an explicit candidate, not native selection proof.
        assets::BigArchive boot(big/"miscboot.big");std::vector<const assets::BigEntry*> candidates;
        for(const auto& e:boot.entries())if(e.path.starts_with("data/colourcubes/")&&e.path.ends_with(".rgb"))candidates.push_back(&e);
        if(candidates.size()==1){bytes=boot.read(*candidates[0]);selected=candidates[0]->path;std::cout<<"COLOUR_CUBE_CANDIDATE requested="<<name<<" absent; unique shipped="<<selected<<" [selection INFERRED]\n";}
    }
    if(bytes.size()!=32*32*32*3)throw std::runtime_error("grade: missing/unsupported original colour cube "+name);
    assets::SkateTexture out;out.name=selected;out.width=1024;out.height=32;out.rgba.resize(1024*32*4);
    std::vector<bool> seen(32*32*32);
    for(std::uint32_t z=0;z<32;++z)for(std::uint32_t y=0;y<32;++y)for(std::uint32_t x=0;x<32;++x){
        const auto micro=((x&7)+((4*y)&24))*4,macro=(y>>4)+2*(z>>2),bank=((y>>3)+(z>>2))&1;
        const auto offset=2*(2*((x>>5)+macro)*256+(micro&~15u))+(micro&15)+(z&3)*256+((16*y)&16);
        const auto swizzle=((2*((x>>3)+2*bank))&6)+bank;
        const auto index=(256*((8*swizzle)&8)+256*((offset>>6)&7)+32*(swizzle&~1u)+8*(offset&~511u)+(offset&63))/4;
        if(index>=seen.size()||seen[index])throw std::runtime_error("grade: invalid tiled volume permutation");seen[index]=true;
        auto* dest=out.rgba.data()+4*(y*1024+z*32+x);for(unsigned c=0;c<3;++c)dest[c]=bytes[index*3+c];dest[3]=255;
    }
    std::cout<<"RETAIL_COLOUR_LUT "<<selected<<" [original tiled RGB; flattening bridge]\n";return out;
}
RetailWorldLighting load_retail_world_materials(assets::SkateMap& map,const std::filesystem::path& big,std::string_view location,const assets::WorldSky* native_sky,
                                                const std::filesystem::path& water_tables){
    // ==== retail direct ==== the frames come with the world stream's RX2 geometry; the converted private\<map>.s3frames sidecar of
    // the old .skate maps is no longer read (research/RETAIL_DIRECT.md).
    if(map.frames_applied)std::cout<<"NATIVE_WORLD_FRAMES from the world stream (RX2 frames read with the geometry)\n";
    else std::cout<<"NATIVE_WORLD_FRAMES none: this map is not a native district stream\n";
    const auto db_shared = assets::shared_attrib_database(big/"db.big"); const auto& db = *db_shared;
    const auto* env=db.find_collection("material_envattributes","default");
    const auto* loc=db.find_collection("render_locations",location);
    if(!env||!loc)throw std::runtime_error("world: missing environment/location collection");
    RetailWorldLighting lighting;
    // Private data extracted from the verified TU3 mapped image; no guessed PCA coefficients.
    // ==== dev setup ==== the retail cache's copy (tools/retail_cache write_water), else the older private sidecar.
    skate3::io::ifstream water_file(water_tables.empty()?std::filesystem::path("private/retail-water.s3water"):water_tables,std::ios::binary);
    if(water_file){
        std::array<char,8> magic{};water_file.read(magic.data(),8);
        if(std::string_view(magic.data(),8)!="S3WATER1")throw std::runtime_error("water: invalid table header");
        std::array<std::uint8_t,3240> data{};water_file.read(reinterpret_cast<char*>(data.data()),data.size());
        if(!water_file||water_file.peek()!=std::char_traits<char>::eof())throw std::runtime_error("water: invalid table length");
        for(unsigned frame=0;frame<30;++frame){
            for(unsigned c=0;c<3;++c)lighting.water_frames[frame][0][c]=be_float(data,frame*12+c*4)*(1.f/255.f);
            for(unsigned row=0;row<6;++row)for(unsigned c=0;c<4;++c)
                lighting.water_frames[frame][row+1][c]=be_float(data,360+frame*96+row*16+c*4)*(1.f/255.f);
            lighting.water_frames[frame][0][3]=1;
        }lighting.has_water=true;std::cout<<"NATIVE_WATER TU3 PCA tables:30 frames; reference scheduling [INFERRED]\n";
    }
    const auto* rendering=db.find_collection("rendering","default");if(!rendering)throw std::runtime_error("tree light: missing rendering/default");
    const auto raw=[&](std::uint64_t key){const auto f=db.resolve_field(*rendering,key);if(!f||!f->value)throw std::runtime_error("tree light: missing source field");return f->value->raw;};
    for(unsigned i=0;i<4;++i){lighting.direction[i]=be_float(raw(0xD900AEF7EA4D75A2ull),i*4);lighting.response[i]=be_float(raw(0x222CBA2D46EA6839ull),i*4);}
    lighting.view_y=be_float(raw(0x9CDB53D164E5DA30ull),0);lighting.view_z=be_float(raw(0x0279CCE002B46BC4ull),0); // y 9CDB (0.02), z 0279 (0.4): 828018B8..C8
    const auto globals=field(db,*env,"g_envattributes").vector4_array();
    // ==== retail direct ==== the world row's sky from the game data only (the converted private\retail-sky sidecar was never in the
    // game folder, so every world there already ran this way; research/RETAIL_DIRECT.md)
    if(native_sky){
        assets::SkaterModel sky; // ==== world streaming ==== the world row's sky from the game data
        sky.vertices=native_sky->vertices;sky.indices=native_sky->indices;sky.textures.assign(native_sky->textures.begin(),native_sky->textures.end());
        const auto vertex_base=static_cast<std::uint32_t>(map.geometry.vertices.size());
        const auto material_id=static_cast<std::uint32_t>(map.materials.size()+1);
        const auto texture_base=static_cast<std::uint32_t>(map.textures.size());
        assets::SkateMaterial m;m.name="__retail_sky";auto& r=m.retail.emplace();r.shader="sky.default";r.family=40;
        r.bindings={{"diffuse",texture_base+1,0,false,false},{"specular",texture_base+2,0,true,true}};
        const auto a=db.resolve_field(*loc,0x2E9AAECD1C29F81Full);
        if(!a||!a->value)throw std::runtime_error("sky: missing authored anchor");
        r.parameters.push_back({"skyAnchor",{std::to_string(a->value->as_float())}});
        map.materials.push_back(std::move(m));map.textures.insert(map.textures.end(),sky.textures.begin(),sky.textures.end());
        for(auto v:sky.vertices){v.material=material_id;map.geometry.vertices.push_back(v);}
        for(auto i:sky.indices)map.geometry.indices.push_back(vertex_base+i);
        std::cout<<"RETAIL_SKY vertices="<<sky.vertices.size()<<" triangles="<<sky.indices.size()/3<<" from the game data ("<<native_sky->model<<")\n";
    }
    if(globals.size()<3)throw std::runtime_error("world: short g_envattributes");
    const auto& s=field(db,*loc,"sun_position").raw;
    std::array<float,4> sun{be_float(s,0),be_float(s,4),be_float(s,8),0};
    if(viewer::scene_sun_yaw_degrees!=0.f){const float yaw=viewer::scene_sun_yaw_degrees*3.14159265358979f/180.f,c=std::cos(yaw),si=std::sin(yaw);const float x=sun[0],z=sun[2];sun[0]=x*c+z*si;sun[2]=-x*si+z*c;} // see scene_sun.hpp
    const auto len=std::sqrt(sun[0]*sun[0]+sun[1]*sun[1]+sun[2]*sun[2]);
    if(!(len>0))throw std::runtime_error("world: invalid authored sun");for(unsigned i=0;i<3;++i)sun[i]/=len;
    const std::set<std::string> supported{"defaultenvironment_defaultPS","baseenvironment_defaultPS",
      "decalenvironment_defaultPS","decalenvironment_tileable_defaultPS","decalenvironment_simple_defaultPS",
      "decalenvironment_simple_tileable_defaultPS","decal2environment_defaultPS","alphatestdefaultenvironment_defaultPS","baseenvironmentreflective_defaultPS","baseenvironmentreflective_simple_defaultPS","sky_defaultPS","tree_defaultPS","treeanimate_defaultPS","water_defaultPS","flowingwater_defaultPS","wateralpha_defaultPS","flowingwateralpha_defaultPS","environmentdiffuse_defaultPS","ocean_defaultPS","oceanreflection_defaultPS",
      "environmentparkdecal_defaultPS","environmentparkdiffuse_defaultPS","environmentparkalphatest_defaultPS",
      // ==== proxy world ==== material proxyworld.default (TU3's far LOD, research/RENDER_CULL_LOD.md 1.6): i_diffuse, m_params,
      // g_envattributes[2]; proxyworld_defaultVS passes uv (o0) and fog (o1): map.frag layout 5 (bank word 25)
      "proxyworld_defaultPS",
      // ==== incandescent ==== material_incandescent default / backlituvscroll / transparent (effects baseincandescent /
      // scrollincandescent / transparentincandescent): emissive signs and lights, i_diffuse + m_params + g_envattributes[2] (map.frag layout 8)
      "baseincandescent_defaultPS","scrollincandescent_defaultPS","transparentincandescent_defaultPS"};
    std::map<std::string,std::optional<assets::AttribMaterial>> resolved;
    // ==== big screens ==== (docs/rendering/WORLD_MATERIALS.md) RECOVERED: a material of the effect `videoscreen` (5DC93B4A) gets PostFX's
    // main target as its texture whatever it names itself (827E596C; the names are placeholders, "JUMBO TRON TEMP"): the frame before,
    // finished, without the lens look and the HUD. The renderer refills this texture (vk_renderer.cpp record_video_screen).
    std::uint32_t screen=0;
    for(auto& m:map.materials){
        if(!m.retail||m.retail->shader!="incandescent.videoscreen")continue;
        if(!screen){
            assets::SkateTexture t;t.name="__video_screen";t.width=1152;t.height=640;t.rgba.resize(std::size_t(t.width)*t.height*4);
            map.textures.push_back(std::move(t));screen=static_cast<std::uint32_t>(map.textures.size());
        }
        m.textures[0]=screen;
        for(auto& b:m.retail->bindings)if(b.role=="diffuse")b.texture=screen;
    }
    const auto bank_id=static_cast<std::uint32_t>(map.textures.size()+1);
    // 96 words: 0..63 as before, 64..95 the skate.Park programs' inputs (written for those materials only).
    constexpr std::uint32_t width=256,words_per_material=96;
    const auto total=map.materials.size()*words_per_material;
    assets::SkateTexture bank;bank.name="__native_world_inputs";bank.width=width;
    bank.height=static_cast<std::uint32_t>((total+width-1)/width);bank.rgba.resize(std::size_t(width)*bank.height*4);
    auto word=[&](std::size_t row,unsigned index,std::uint32_t value){
        auto* p=bank.rgba.data()+(row*words_per_material+index)*4;
        for(unsigned j=0;j<4;++j)p[j]=static_cast<std::uint8_t>(value>>(8*j));
    };
    auto number=[&](std::size_t row,unsigned index,float value){if(!std::isfinite(value))throw std::runtime_error("world: nonfinite input");word(row,index,std::bit_cast<std::uint32_t>(value));};
    auto four=[&](std::size_t row,unsigned index,const auto& values){for(unsigned i=0;i<4;++i)number(row,index+i,values[i]);};
    std::vector<std::size_t> selected;
    std::vector<std::size_t> scrolling; // ==== UV scroll ==== scrollincandescent materials (bank words 28 / 29)
    std::set<std::pair<float,float>> scroll_seen;
    std::size_t tree_animated=0,tree_still=0; // ==== tree animation ==== treeanimate materials with / without the sway inputs
    constexpr const char* roles[]{"diffuse","lightmap","normal","specular","decal","detail","macrooverlay","noise","normal2"};
    // ==== skate.Park pieces ==== (environmentpark{decal,diffuse,alphatest}_defaultPS). Their inputs are loaded on the first such
    // material, so a world without park pieces (University) is untouched. The projected lightmap texture follows the bank.
    std::optional<assets::SkateTexture> park_texture;
    std::array<float,4> park_row0{},park_row1{},park_exp_bias{};
    int park_state=0; // 0 not tried, 1 ready, -1 unavailable (the pieces keep the diagnostic path)
    std::size_t park_materials=0,park_black=0;
    std::size_t dmo_default=0,dmo_park_only=0,dmo_unsupported=0; // DMO materials: with the `default` program, `skatepark` only, neither
    std::size_t ocean_materials=0,ocean_reflections=0,ocean_unsupported=0; // the world's water model (ocean / oceanreflection)
    std::size_t world_skatepark=0; // static world materials whose effect has a `skatepark` program (0x82791CC0, round 13)
    // ==== DMOs ==== TheProjectedLightMapManager (singleton 828110D0, research/park_editor/remaining.md 6.2.3) in a world without a
    // projected lightmap: its default 8280FD18 (the render init 827FDAE8, a skate.Park world's unload 828A2A08 and the asset
    // callbacks 82810080 / 82810158; RECOVERED) binds the registered asset XBox2GraphicsMan+0x12160 = RwHash64String of the string the
    // boot 826D35F8 hands to its ctor 82811B88, "missingtexture.Texture" (miscboot.big globaltextures.rx2, the 256 x 256 DXT1
    // "MISSING TEXTURE" card loaded at boot by 828023B0), and 828101C0's transform for the bounds (10000, 100000, 10000, 100000).
    // A skate.Park world loads its own (828A21A0 stage 1 -> 8280FDC0). The skatepark-based DMO programs (`highlight`, 0x14D5E4F4)
    // read it in an open world (state 55's held props). Loaded on the first DMO material of a world without a park lightmap.
    std::optional<assets::SkateTexture> default_projected;
    std::array<float,4> default_row0{},default_row1{};
    int default_state=0; // 0 not tried, 1 ready, -1 unavailable (word 41 stays the white slot)
    std::size_t dmo_default_projected=0;
    // g_DynamicShadowColour / g_ExponentialShadowColour (S+256 / S+272 of the shadow settings block): RECOVERED, 827FFFB0
    // 82800D60..82800DB4 stores the vector at 8232FA70 = (0.2, 0.2, 0.2, 1) into both (and S+288) when S+0 != 1, i.e. outside
    // the park editor (csm_park_edit sets S+0; research/SHADOWS.md 2).
    constexpr std::array<float,4> park_shadow_colour{0.2f,0.2f,0.2f,1.f};
    const auto park_ready=[&]{
        if(park_state)return park_state>0;
        park_state=-1;
        try{
            const auto dlc=assets::find_dlc_bigs();
            // ==== loading times ==== the lookup below (db.big, then every DLC pack's vaults when db.big has no record: every map that
            // is not a base park, i.e. every open-world and character-creator load, since the dropper palette's park pieces ask) is a
            // pure function of the files: its result is kept per process (key: db.big, the map, the DLC packs). HOST.
            static std::mutex lookup_mutex;
            static std::map<std::string,std::optional<ParkLightmap>> lookups;
            std::string lookup_key=big.string()+"|"+map.name;
            for(const auto& d:dlc)lookup_key+="|"+d.string();
            std::optional<ParkLightmap> plm;
            bool looked_up=false;
            {std::lock_guard lock(lookup_mutex);if(const auto f=lookups.find(lookup_key);f!=lookups.end()){plm=f->second;looked_up=true;}}
            static const bool ab_old=[]{char* v=nullptr;std::size_t n=0;const bool old=_dupenv_s(&v,&n,"SKATE3_LOADING_AB")==0&&v&&std::string_view(v)=="old";std::free(v);return old;}();
            if(ab_old)looked_up=false; // SKATE3_LOADING_AB=old (HOST A/B): the lookup every load, as before
            const auto lookup_began=std::chrono::steady_clock::now();
            if(!looked_up)plm=park_lightmap_in(db,map.name);
            if(!looked_up&&!plm){ // a DLC park: its world collections are in the pack's own vaults (collections only, base schema)
                const assets::BigArchive base(big/"db.big");
                const auto* sv=base.find("data/db/skaterschema.vlt");const auto* sb=base.find("data/db/skaterschema.bin");
                if(!sv||!sb)throw std::runtime_error("db.big has no skaterschema");
                const auto schema_vlt=base.read(*sv),schema_bin=base.read(*sb);
                for(const auto& path:dlc){
                    if(plm)break;
                    std::optional<assets::BigArchive> pack;
                    try{pack.emplace(path);}catch(const std::exception& e){std::cout<<"NATIVE_PARK skipped "<<path.filename().string()<<": "<<e.what()<<'\n';continue;}
                    for(const auto& e:pack->entries()){
                        if(!e.path.starts_with("data/db/")||!e.path.ends_with(".vlt")||e.path.find("skaterschema")!=std::string::npos)continue;
                        const auto* bin=pack->find(e.path.substr(0,e.path.size()-4)+".bin");if(!bin)continue;
                        try{
                            const auto vault=assets::AttribDatabase::load(schema_vlt,schema_bin,pack->read(e),pack->read(*bin));
                            if((plm=park_lightmap_in(vault,map.name)))break;
                        }catch(const std::exception& x){std::cout<<"NATIVE_PARK skipped "<<path.filename().string()<<' '<<e.path<<": "<<x.what()<<'\n';}
                    }
                }
            }
            if(!looked_up){
                std::lock_guard lock(lookup_mutex);lookups[lookup_key]=plm;
                std::cout<<"NATIVE_PARK projected lightmap lookup "<<std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-lookup_began).count()<<" ms ("<<dlc.size()<<" DLC packs)\n";
            }
            if(!plm){std::cout<<"NATIVE_PARK "<<map.name<<" has no projected lightmap (not a park world); park pieces keep the diagnostic path"<<(looked_up?" (looked up by an earlier load)":"")<<"\n";return false;}
            // TU3 loads the asset through every mounted archive (base boot data, then the DLC packs: dlcbig:).
            const auto path="data/content/textures/"+plm->name+".rx2";
            std::vector<std::filesystem::path> archives{big/"miscboot.big"};archives.insert(archives.end(),dlc.begin(),dlc.end());
            std::vector<std::uint8_t> rx2;std::filesystem::path from;
            for(const auto& a:archives){
                try{const assets::BigArchive b(a);if(const auto* e=b.find(path)){rx2=b.read(*e);from=a;break;}}catch(const std::exception&){}
            }
            if(rx2.empty()){std::cout<<"NATIVE_PARK "<<path<<" is in no archive; park pieces keep the diagnostic path\n";return false;}
            auto t=assets::decode_cas_texture(rx2,plm->name+".Texture");
            // Stored like the package's textures (rows flipped): the translated fetch flips V back (s3_world_grad).
            const std::size_t pitch=std::size_t(t.width)*4;
            for(std::uint32_t y=0;y<t.height/2;++y)std::swap_ranges(t.rgba.begin()+std::ptrdiff_t(y*pitch),t.rgba.begin()+std::ptrdiff_t((y+1)*pitch),t.rgba.begin()+std::ptrdiff_t((t.height-1-y)*pitch));
            const float a2=plm->bounds[0],a3=plm->bounds[1],a4=plm->bounds[2],a5=plm->bounds[3];
            const float dx=a3-a2,dz=a5-a4;
            if(!(dx!=0.f)||!(dz!=0.f)||!(sun[1]!=0.f))throw std::runtime_error("degenerate projected lightmap transform");
            const float ry=1.f/sun[1]; // g_vLightDir.y: the same normalized authored sun as bank words 8..11 (INFERRED bridge)
            park_row0={0.f,ry*(sun[2]*(1.f/std::fabs(dz))),1.f/dz,-(a4/dz)};
            park_row1={1.f/dx,ry*(sun[0]*(-1.f/std::fabs(dx))),0.f,-(a2/dx)};
            // g_CSMExpBias (S+224): x, y, z from rendering fields 391A7E928342838E, 355F099BB1E17D37, 9F411DAF1C905D9A of the active
            // shadow collection (827FFFB0 82800994..82800AE4); gameplay uses cascade_shadowmap, which authors none of them, so Attrib's
            // null default (0.0 at 830D0850) is read. RECOVERED. With z = 0 the exponential term is exp(0) = 1.
            if(const auto* csm=db.find_collection("rendering","cascade_shadowmap")){
                constexpr std::uint64_t keys[3]{0x391A7E928342838Eull,0x355F099BB1E17D37ull,0x9F411DAF1C905D9Aull};
                for(unsigned k=0;k<3;++k)if(const auto f=db.resolve_field(*csm,keys[k]);f&&f->value)park_exp_bias[k]=f->value->as_float();
            }else throw std::runtime_error("rendering/cascade_shadowmap missing");
            std::cout<<"NATIVE_PARK projected lightmap "<<plm->name<<' '<<t.width<<'x'<<t.height<<" from "<<from.filename().string()<<" x "<<a2<<".."<<a3
                     <<" z "<<a4<<".."<<a5<<" exp_bias "<<park_exp_bias[0]<<','<<park_exp_bias[1]<<','<<park_exp_bias[2]
                     <<" [RECOVERED TheProjectedLightMapManager 8280FDC0 / 828101C0]\n";
            park_texture=std::move(t);park_state=1;
            return true;
        }catch(const std::exception& e){std::cout<<"NATIVE_PARK unavailable: "<<e.what()<<'\n';return false;}
    };
    const auto default_ready=[&]{ // ==== DMOs ==== the default projected lightmap (8280FD18), see default_projected above
        if(default_state)return default_state>0;
        default_state=-1;
        { // HOST A / B switch (with main.cpp's fade): SKATE3_DMO_FADE=0 keeps the white slot
            char* off=nullptr;std::size_t len=0;
            const bool disabled=_dupenv_s(&off,&len,"SKATE3_DMO_FADE")==0&&off!=nullptr&&std::string_view(off)=="0";std::free(off);
            if(disabled){std::cout<<"NATIVE_DMO default projected lightmap off (SKATE3_DMO_FADE=0: the white slot)\n";return false;}
        }
        try{
            const assets::BigArchive boot(big/"miscboot.big");
            const auto* entry=boot.find("data/content/textures/globaltextures.rx2");
            if(!entry)throw std::runtime_error("globaltextures.rx2 missing from miscboot.big");
            const auto rx2=boot.read(*entry);
            std::string error;
            auto t=assets::decode_named_rx2_texture(rx2,"missingtexture.Texture",nullptr,&error);
            if(!t)throw std::runtime_error("missingtexture.Texture: "+error);
            t->name="missingtexture.Texture";
            // Stored like the package's textures (rows flipped): the translated fetch flips V back (s3_world_grad), as the park lightmap.
            const std::size_t pitch=std::size_t(t->width)*4;
            for(std::uint32_t y=0;y<t->height/2;++y)std::swap_ranges(t->rgba.begin()+std::ptrdiff_t(y*pitch),t->rgba.begin()+std::ptrdiff_t((y+1)*pitch),t->rgba.begin()+std::ptrdiff_t((t->height-1-y)*pitch));
            // 828101C0 with 8280FD18's bounds a2 = 10000 (G1_SAMPLERATES), a3 = 100000 (0x47C35000), a4 = 10000, a5 = 100000 (RECOVERED);
            // the same rows as the park's (park_ready above).
            constexpr float a2=10000.f,a3=100000.f,a4=10000.f,a5=100000.f;
            const float dx=a3-a2,dz=a5-a4;
            if(!(sun[1]!=0.f))throw std::runtime_error("degenerate projected lightmap transform");
            const float ry=1.f/sun[1];
            default_row0={0.f,ry*(sun[2]*(1.f/std::fabs(dz))),1.f/dz,-(a4/dz)};
            default_row1={1.f/dx,ry*(sun[0]*(-1.f/std::fabs(dx))),0.f,-(a2/dx)};
            std::cout<<"NATIVE_DMO default projected lightmap "<<t->name<<' '<<t->width<<'x'<<t->height<<" from miscboot.big globaltextures.rx2, bounds x "
                     <<a2<<".."<<a3<<" z "<<a4<<".."<<a5<<" [RECOVERED TheProjectedLightMapManager default 8280FD18; XBox2GraphicsMan+0x12160 82811B88]\n";
            default_projected=std::move(*t);default_state=1;
            return true;
        }catch(const std::exception& e){std::cout<<"NATIVE_DMO default projected lightmap unavailable (white slot): "<<e.what()<<'\n';return false;}
    };
    for(std::size_t i=0;i<map.materials.size();++i){
        auto& m=map.materials[i];if(!m.retail)continue;const auto& r=*m.retail;
        if(!resolved.contains(r.shader))resolved[r.shader]=assets::resolve_material(db,r.shader);
        const auto& material=resolved.at(r.shader);if(!material||!material->effect)continue;
        if(*material->effect=="dynamicobject"||*material->effect=="alphatestdynamicobject"){
            // ==== DMOs ==== (material_dynamicobject default / alphatest: skate.Park objects of the dynamic categories and the open
            // world's dynamic objects). cLivingWorldPresEntity::Update 0x827C1188 picks the state-0 technique by RenderMan+0x34786, which
            // only 8279EBA0 writes: the world-load message 0x4B6965CE that 828A2D28 broadcasts with the world's IsSkatePark
            // (0C54AD24155E3220), so it is set for the whole stay in a park world (riding and the editor) and clear elsewhere (RECOVERED,
            // research/park_editor/remaining.md 6.2.3). Set: `skatepark` = dynamicobject*_skateparkPS (CSM, projected lightmap, the
            // exponential shadow; m_params, g_envattributes[2], g_vLightDir; i_detail / i_diffuse / i_specular / i_normal), the park
            // programs' inputs. Clear: `default` = dynamicobject*_defaultPS (CSM from the depth atlas with g_CSMSelfBias, shadowWorld
            // = the renderer's static world-shadow map and rows (research/SHADOWS.md 8), m_params[0..1]). Both from the RECOVERED
            // SetTechnique tables (cull/techs.json), the same VS
            // (dynamicobject_defaultVS = the park alphatest VS without i_tint_colour: map.frag layout 4, o6.y = i_detailNormalUVScale).
            // Words: 24 = the `default` program, 27 = the `skatepark` program (0 without the park inputs: a world without a projected
            // lightmap), 26 = 1 marks a DMO (map.frag picks 24 / 27 by the frame's park_flags.x = RenderMan+0x34786).
            const bool alphatest=*material->effect=="alphatestdynamicobject";
            bool inputs_complete=!material->m_params.empty();
            for(const char* role:{"diffuse","normal","specular","detail"}){const auto* b=r.binding(role);if(!b||!b->texture)inputs_complete=false;}
            const auto* detail_scale=r.parameter("detailNormalUVScale");
            if(!detail_scale||detail_scale->values.empty())inputs_complete=false;
            if(!inputs_complete){++dmo_unsupported;continue;} // explicit unsupported input set; retains the diagnostic path
            // `default` reads m_params[0] and m_params[1] (c14 / c15) in both effects; `skatepark` m_params (dynamicobject) or
            // m_params[0..1] (alphatest). A material that authors fewer rows keeps the diagnostic path for that program.
            const bool default_ok=material->m_params.size()>=2u;
            const bool park_ok=material->m_params.size()>=(alphatest?2u:1u)&&park_ready();
            if(!default_ok&&!park_ok){++dmo_unsupported;continue;}
            four(i,0,material->m_params[0]);four(i,4,globals[2]);four(i,8,sun);
            four(i,12,std::array<float,4>{0,0,1,0});four(i,16,std::array<float,4>{0,0,0,0});
            for(unsigned k=0;k<9;++k){const auto* b=r.binding(roles[k]);word(i,32+k,b?b->texture:0);}
            number(i,21,std::stof(detail_scale->values.front()));
            if(material->m_params.size()>=2u)four(i,48,material->m_params[1]);
            four(i,84,std::array<float,4>{1.f,1.f,1.f,1.f}); // no i_tint_colour (o7 not read)
            // g_DynamicShadowColour / g_ExponentialShadowColour (S+256 / S+272, every frame outside the park editor's set) and
            // g_CSMExpBias (S+224, Attrib's null 0.0 without a park world's collection) are frame values, so the `highlight` /
            // 0x14D5E4F4 programs (skatepark-based) read them in an open world too. Their projected lightmap there: the manager's
            // default (8280FD18, RECOVERED): missingtexture.Texture with the bounds (10000, 100000, 10000, 100000), which put every
            // open-world position outside the card (u, v ~ -0.11): the edge texel (134, 134, 134) whether the sampler clamps
            // (samplers[1], I) or wraps (u, v ~ 0.89: the same grey). Same texture slot (bank_id + 1): a world has one or the other.
            four(i,72,park_exp_bias);four(i,76,park_shadow_colour);four(i,80,park_shadow_colour);
            if(park_ok){
                word(i,41,bank_id+1);word(i,42,0); // the projected lightmap; the exponential atlas inert (see the park pieces)
                four(i,64,park_row0);four(i,68,park_row1);
                ++park_materials;
            }else if(!park_ready()&&default_ready()){
                word(i,41,bank_id+1);word(i,42,0); // the default projected lightmap (8280FD18)
                four(i,64,default_row0);four(i,68,default_row1);
                ++dmo_default_projected;
            }
            word(i,25,4u);word(i,26,1u);
            word(i,24,default_ok?program_id(*material->effect+"_defaultPS"):0u);
            word(i,27,park_ok?program_id(*material->effect+"_skateparkPS"):0u);
            word(i,31,0x53335732u);selected.push_back(i);++(default_ok?dmo_default:dmo_park_only);
            continue;
        }
        if(*material->effect=="scrollincandescent"){
            // ==== UV scroll ==== (research/UV_SCROLL_TICKER.md; the University stadium's "PORT CARVERTON LAND SHARKS" band). RECOVERED:
            // scrollincandescent_defaultVS (shaders_final.big) writes o0.xy = uv0 + g_fAnimationTime.x * (i_uAnimationSpeed.x,
            // i_vAnimationSpeed.x) (ucode 10..14); the effect's generated instance SetParameter 0x82CE4EF8 keeps a pointer to each
            // speed the instance supplies (FNV-1 0xD9C283E5 / 0x9E32E162), else to the zero vector 0x8307DF80, and its bind
            // 0x82CE4E60 copies them to VS c7 / c8. The instance's values are the mesh material's own float parameters
            // uAnimationSpeed / vAnimationSpeed (the RX2 material table, w1 = 0x20000, read by assets/world_district.cpp), as for
            // i_detailNormalUVScale / detailNormalUVScale (INFERRED name mapping: the i_ prefix of the effect's instance inputs).
            // Its pixel program (identical to baseincandescent_defaultPS) is not ported: map.frag keeps the diagnostic shading.
            float speed[2]{};
            for(unsigned k=0;k<2;++k){const auto* p=r.parameter(k?"vAnimationSpeed":"uAnimationSpeed");if(p&&!p->values.empty())speed[k]=std::stof(p->values.front());}
            number(i,28,speed[0]);number(i,29,speed[1]);
            scrolling.push_back(i);
            if(scroll_seen.insert({speed[0],speed[1]}).second)
                std::cout<<"UV_SCROLL "<<r.shader<<" (effect scrollincandescent) uAnimationSpeed "<<speed[0]<<" vAnimationSpeed "<<speed[1]<<" [first material "<<m.name<<"]\n";
        }
        // (videoscreen_defaultPS and its VS are baseincandescent's, instruction for instruction)
        const auto program=(*material->effect=="videoscreen"?"baseincandescent":*material->effect)+"_defaultPS";if(!supported.contains(program))continue;
        const bool park=program.starts_with("environmentpark");
        // material_water default / flowing / alpha / flowingalpha (effects water, flowingwater, wateralpha, flowingwateralpha): the
        // alpha programs are the same ALU, textures and VS with a blended alpha out (max(r1.z, m_params[3].w)).
        const bool still_water=program=="water_defaultPS"||program=="wateralpha_defaultPS";
        const bool water=still_water||program=="flowingwater_defaultPS"||program=="flowingwateralpha_defaultPS";
        // proxyworld.default carries more rows; proxyworld_defaultPS binds m_params with count 1 (row 0 = bank words 0..3).
        const bool ocean_program=program=="ocean_defaultPS"||program=="oceanreflection_defaultPS"; // three rows each (checked below)
        if(material->m_params.empty()||(material->m_params.size()!=1&&!park&&program!="sky_defaultPS"&&program!="treeanimate_defaultPS"&&!water&&!ocean_program&&program!="proxyworld_defaultPS"))throw std::runtime_error("world: unsupported m_params count for "+r.shader);
        if(park){
            // The bindings each program samples (translated metadata): diffuse, normal, specular; + decal, detail (decal); + detail
            // (alphatest). The VS take i_detailNormalUVScale (decal, alphatest) and i_tint_colour; alphatest reads m_params[1].
            const bool decal=program=="environmentparkdecal_defaultPS",alphatest=program=="environmentparkalphatest_defaultPS";
            bool inputs_complete=true;
            const auto bound=[&](const char* role){const auto* b=r.binding(role);if(!b||!b->texture)inputs_complete=false;};
            bound("diffuse");bound("normal");bound("specular");
            if(decal){bound("decal");bound("detail");}
            if(alphatest)bound("detail");
            const auto* detail_scale=r.parameter("detailNormalUVScale");
            if((decal||alphatest)&&(!detail_scale||detail_scale->values.empty()))inputs_complete=false;
            if(alphatest&&material->m_params.size()<2)inputs_complete=false;
            if(!inputs_complete||!park_ready())continue; // explicit unsupported input set; retains the diagnostic path
            four(i,0,material->m_params[0]);four(i,4,globals[2]);four(i,8,sun);
            four(i,12,std::array<float,4>{0,0,1,0});four(i,16,std::array<float,4>{0,0,0,0});
            for(unsigned k=0;k<9;++k){const auto* b=r.binding(roles[k]);word(i,32+k,b?b->texture:0);}
            word(i,41,bank_id+1); // skateparkProjectedLightmap: pushed right after the bank
            word(i,42,0);         // shadowAtlasExponential: not rendered by the port (slot 0 = white); inert, see g_CSMExpBias
            if(detail_scale&&!detail_scale->values.empty())number(i,21,std::stof(detail_scale->values.front()));
            number(i,23,r.parameter("embeddedDecal")?1.f:0.f); // decal VS o4.w (the PS's CSM dp4 w), as for the world decal VS
            if(material->m_params.size()>1)four(i,48,material->m_params[1]);
            four(i,64,park_row0);four(i,68,park_row1);four(i,72,park_exp_bias);
            four(i,76,park_shadow_colour);four(i,80,park_shadow_colour);
            // i_tint_colour (VS c15 / c13 / c12 -> o7 / o6 / o7, multiplied into the squared diffuse): RECOVERED, the piece's block A
            // tint with w = 1 (sub_82868318), copied unchanged to the presentation entity (+560, sub_82869560) and set per mesh
            // by sub_82868EB8. No tint (a user layout, tag 1): xcore::tRGBA::kWhite (1, 1, 1, 1), the reader's tag < 2 value.
            const auto tint=m.park_tint.value_or(std::array<float,3>{1.f,1.f,1.f});
            if(tint[0]==0.f&&tint[1]==0.f&&tint[2]==0.f)++park_black;
            four(i,84,std::array<float,4>{tint[0],tint[1],tint[2],1.f});
            word(i,25,decal?2u:alphatest?4u:3u); // map.frag: the park VS interpolator layout
            word(i,24,program_id(program));word(i,31,0x53335732u);selected.push_back(i);++park_materials;
            continue;
        }
        if(program=="ocean_defaultPS"||program=="oceanreflection_defaultPS"){
            // material_ocean default / reflection (effects ocean / oceanreflection; the world row's water model, assets::load_world_water).
            // ocean_defaultPS samples i_normal and i_normal2 (uv * m_params[1].w), i_macrooverlay (uv * i_macroOverlayUVScale: VS o3.x),
            // i_lightmap (the second uv set) and the i_environment cube, and reads m_params[0..2], g_vLightDir, g_vViewPos,
            // g_envattributes[2] and the water PCA tables (g_fPcaMean / g_fPcaWeights*, as water_defaultPS). oceanreflection_defaultPS
            // samples i_diffuse and reads m_params (row 0) and g_envattributes[2]; its alpha fades with the height (VS o0.z = position.y)
            // between m_params.z and .y. Translated bindings / listings (RECOVERED); pass `alpha` for the reflection (Attrib).
            const bool ocean=program=="ocean_defaultPS";
            bool complete=material->m_params.size()>=(ocean?3u:1u);
            const auto bound=[&](const char* role){const auto* b=r.binding(role);if(!b||!b->texture)complete=false;};
            const auto* scale=r.parameter("macroOverlayUVScale");
            if(ocean){
                if(!lighting.has_water)complete=false; // the PCA tables (private/retail-water.s3water)
                bound("normal");bound("normal2");bound("macrooverlay");bound("lightmap");
                const auto* b=r.binding("environment");
                if(!b||!b->texture||b->texture>map.textures.size())complete=false;
                else{const auto& t=map.textures[b->texture-1];if(!t.width||t.height!=6*t.width)complete=false;}
                if(!scale||scale->values.empty())complete=false;
            }else bound("diffuse");
            if(!complete){++ocean_unsupported;continue;} // explicit unsupported input set; retains the diagnostic path
            four(i,0,material->m_params[0]);four(i,4,globals[2]);four(i,8,sun);
            four(i,12,std::array<float,4>{0,0,1,0});four(i,16,std::array<float,4>{0,0,0,0});
            if(ocean){for(unsigned row=1;row<3;++row)four(i,44+row*4,material->m_params[row]);number(i,20,std::stof(scale->values.front()));}
            for(unsigned k=0;k<9;++k){const auto* b=r.binding(roles[k]);word(i,32+k,b?b->texture:0);}
            word(i,25,ocean?6u:7u); // map.frag: the ocean / oceanreflection VS interpolator layouts
            if(!ocean)m.alpha_mode=2; // pass `alpha` (blend factors SRC_ALPHA / ONE_MINUS_SRC_ALPHA, the sorted blend pass: INFERRED as water.alpha)
            word(i,24,program_id(program));word(i,31,0x53335732u);word(i,26,2u);word(i,27,0u); // no `skatepark` program
            selected.push_back(i);++(ocean?ocean_materials:ocean_reflections);
            continue;
        }
        const bool simple=program=="alphatestdefaultenvironment_defaultPS"||program=="environmentdiffuse_defaultPS";
        if(still_water&&!lighting.has_water)continue;
        const bool sky=program=="sky_defaultPS";const bool tree=program=="tree_defaultPS"||program=="treeanimate_defaultPS";
        const bool incandescent=program=="baseincandescent_defaultPS"||program=="scrollincandescent_defaultPS"||program=="transparentincandescent_defaultPS"; // i_diffuse only
        const bool proxy=program=="proxyworld_defaultPS"||incandescent; // samples i_diffuse only
        bool complete=true;for(unsigned k=0;k<(sky?0u:proxy?1u:(tree||simple)?2u:4u);++k)if(!r.binding(roles[k])||!r.binding(roles[k])->texture)complete=false;
        if(program=="treeanimate_defaultPS"&&(!r.binding("noise")||!r.binding("noise")->texture))complete=false;
        if(water||program.find("reflective")!=std::string::npos){
            const auto* b=r.binding("environment");
            if(!b||!b->texture||b->texture>map.textures.size())complete=false;
            else {const auto& t=map.textures[b->texture-1];if(!t.width||t.height!=6*t.width)complete=false;}
        }
        if(!complete)continue; // explicit unsupported input set; retains the diagnostic path
        if(water&&material->m_params.size()!=4)throw std::runtime_error("world: water needs four original parameter rows");
        if(still_water&&(!r.binding("normal2")||!r.binding("normal2")->texture))continue;
        if(water)for(unsigned row=1;row<4;++row)four(i,44+row*4,material->m_params[row]);
        four(i,0,material->m_params[0]);four(i,4,globals[2]);four(i,8,sun);
        // Fog is disabled explicitly until the original world frame producer is wired.
        four(i,12,std::array<float,4>{0,0,1,0});four(i,16,std::array<float,4>{0,0,0,0});
        for(unsigned k=0;k<9;++k){const auto* b=r.binding(roles[k]);word(i,32+k,b?b->texture:0);}
        if(program=="decal2environment_defaultPS"){
            // ==== decal2 ==== (research/WORLD_MATERIALS_DECAL2.md) environment.decal2: i_decal2 in word 43 (tools/generate_world_shader.py
            // ROLES), its coordinate the vertex's TEXCOORD3, which only the district loader's packed vertices carry (host_decal2_uv)
            const auto* b=r.binding("decal2");
            if(!b||!b->texture||!m.host_decal2_uv)complete=false;else word(i,43,b->texture);
        }
        for(const auto [name,index]:{std::pair{"macroOverlayUVScale",20u},{"detailNormalUVScale",21u},{"macroOverlayOpacity",22u}}){
            const auto* p=r.parameter(name);if(p&&!p->values.empty())number(i,index,std::stof(p->values.front()));
            // sky_defaultPS samples i_diffuse / i_specular only (the world sky's material binds just those): a model's sky material
            // carrying an unused detail texture (==== trick guide ==== DIST_TrickGuide's skybox1: default_gray) is still complete
            else if(!sky&&((index==21&&r.binding("detail"))||(index!=21&&r.binding("macrooverlay"))))complete=false;
        }
        number(i,23,r.parameter("embeddedDecal")?1.f:0.f);
        if(sky){ // the world row's sky (SkyPresEntity 82792900: at the camera, y = the location's anchor, above) carries skyAnchor; a model's
            // own sky.default material (==== trick guide ==== the DIST_TrickGuide dome, a LooseWorldPresEntity: Update 82791CC0 only sets
            // the technique, the model stays where it was authored) has none: 0, the dome at its authored height (research/SHADOWS.md 10.1).
            // HOST: map.vert still centres a sky on the camera's x / z (the loose dome's centre is the origin: < 4 % parallax at 1.7 km)
            float anchor=0.f;
            if(const auto* p=r.parameter("skyAnchor");p&&!p->values.empty())anchor=std::stof(p->values.front());
            number(i,20,anchor);
            std::cout<<"NATIVE_SKY "<<map.materials[i].name<<" anchor "<<anchor<<(complete?"":" (inputs incomplete)")<<'\n';}
        if(!complete)continue;
        word(i,25,incandescent?8u:proxy?5u:(simple||still_water)?1u:0u);
        if(incandescent){
            // scrollincandescent_defaultVS (RECOVERED, translated listing 10..14): o0.xy = uv + g_fAnimationTime x (i_uAnimationSpeed,
            // i_vAnimationSpeed), o0.zw the second uv set, o1 fog. The speeds are the material's authored uAnimationSpeed /
            // vAnimationSpeed (University's stadium ticker obj_SignsAds_SP_UN_scrltxt_01: 0.25 / 0); baseincandescent_defaultVS has no
            // offset (0 / 0). map.frag reads words 20 / 21.
            const auto speed=[&](const char* name){const auto* p=r.parameter(name);return p&&!p->values.empty()?std::stof(p->values.front()):0.f;};
            const bool scroll=program=="scrollincandescent_defaultPS";
            number(i,20,scroll?speed("uAnimationSpeed"):0.f);number(i,21,scroll?speed("vAnimationSpeed"):0.f);
        }
        // The alpha water programs blend over what is below (the pool floor), the see-through lit signs over their wall or window (solid,
        // they stood on black boxes); the converted map stores them opaque (alpha_mode 0). Blend factors SRC_ALPHA / ONE_MINUS_SRC_ALPHA
        // (the signs' RECOVERED: blend 8307DEE0) and the sorted blend pass are INFERRED.
        if(program=="wateralpha_defaultPS"||program=="flowingwateralpha_defaultPS"||program=="transparentincandescent_defaultPS")m.alpha_mode=2;
        word(i,24,program_id(program));word(i,31,0x53335732u);selected.push_back(i);
        if(program=="treeanimate_defaultPS"){
            // ==== tree animation ==== (research/TREE_ANIMATION.md) treeanimate_defaultVS reads m_params[0..2] (VS c8..c10: the sway
            // amplitudes in .w, the rates m_params[1].xyz and the per-weight phases m_params[2].xyz) with g_fAnimationTime and the mesh's
            // TEXCOORD1.zw weights (the district loader's decal_uv). Row 0 is bank words 0..3 (above), rows 1 / 2 words 48 / 52 (the
            // generated programs' m_params[1..2] slots). Without the weights (the converted package) or the rows the tree stays still.
            if(m.host_animation_weights&&material->m_params.size()>=3){
                four(i,48,material->m_params[1]);four(i,52,material->m_params[2]);m.tree_animation=true;++tree_animated;
                if(tree_animated==1)std::cout<<"TREE_ANIMATION "<<r.shader<<" m_params "<<material->m_params[0][3]<<' '<<material->m_params[1][0]<<','<<material->m_params[1][1]<<','
                                            <<material->m_params[1][2]<<','<<material->m_params[1][3]<<' '<<material->m_params[2][0]<<','<<material->m_params[2][1]<<','
                                            <<material->m_params[2][2]<<','<<material->m_params[2][3]<<" [first material "<<m.name<<"]\n";
            }else ++tree_still;
        }
        // ==== Static world `skatepark` technique ==== (research/SHADOWS.md 10, round 13, RECOVERED): WorldPresEntity /
        // WorldPresEntityOptimesh / LooseWorldPresEntity::Update 0x82791CC0 (vtable +0x10, run per visible entity by SceneRenderView
        // 0x827FA7F0) sets `skatepark` 0x935F85F9 while RenderMan+0x34786 (the world's IsSkatePark) is set, else `default`. Word 26 = 2
        // marks a static world material, word 27 its effect's `skatepark` program (tools/generate_world_shader.py SKATEPARK_ENVIRONMENT;
        // cull/techs.json), 0 for an effect without one (sky, trees, water: SetPass keeps the `default` pass, INFERRED). map.frag picks
        // word 27 while the frame's park_flags.x is set. The programs' extra inputs are frame values (the far set), no bank words.
        {
            static const std::set<std::string> skatepark_effects{"defaultenvironment","baseenvironment","decalenvironment","decal2environment",
              "decalenvironment_tileable","decalenvironment_simple","decalenvironment_simple_tileable","alphatestdefaultenvironment",
              "baseenvironmentreflective","baseenvironmentreflective_simple","environmentdiffuse"};
            word(i,26,2u);
            word(i,27,skatepark_effects.contains(*material->effect)?program_id(*material->effect+"_skateparkPS"):0u);
            if(skatepark_effects.contains(*material->effect))++world_skatepark;
        }
    }
    if(selected.empty())throw std::runtime_error("world: no supported original pixel programs");
    map.textures.push_back(std::move(bank));for(auto i:selected)map.materials[i].native_world_params=bank_id;
    for(auto i:scrolling)map.materials[i].uv_scroll_params=bank_id;
    { // ==== tree animation ==== g_fAnimationTime.y (research/TREE_ANIMATION.md, RECOVERED): Sk8::WorldPresentation's constructor 0x82790FA0
      // builds Attrib::Gen::rendering at +0x1D4 from the collection 0xCC8734BAB1D5BFB0 (rendering / tree, 0x82791074..0x8279108C); Update
      // 0x82791628 copies its field 0xA5EBB314832D0BBB (Attrib's null 0.0 at 0x830D0850 when absent) into g_fAnimationTime.y every frame.
      // treeanimate_defaultVS scales the noise uv's sway by it (o2.xy = uv - (dx, dz) * g_fAnimationTime.y).
        const auto* tree=db.find_collection("rendering","tree");
        if(tree)if(const auto f=db.resolve_field(*tree,0xA5EBB314832D0BBBull);f&&f->value)lighting.animation_time_y=f->value->as_float();
        if(tree_animated||tree_still){
            std::cout<<"TREE_ANIMATION materials="<<tree_animated<<" still="<<tree_still<<" g_fAnimationTime.y="<<lighting.animation_time_y
                     <<(tree?" (rendering/tree field 0xA5EBB314832D0BBB)":" (rendering/tree missing: 0)")<<" [treeanimate_defaultVS sway; map.vert]\n";
            // The swaying mesh nearest the map's spawn: its bounds and weight range (a fixed camera for checks). Vertex material ids are
            // one-based; a mesh's distance = its first vertex's.
            std::uint32_t first=0;float best=1e30f;
            for(const auto& v:map.geometry.vertices)if(v.material&&v.material<=map.materials.size()&&map.materials[v.material-1].tree_animation){
                const float dx=v.position[0]-map.spawn[0],dy=v.position[1]-map.spawn[1],dz=v.position[2]-map.spawn[2],d=dx*dx+dy*dy+dz*dz;
                if(d<best){best=d;first=v.material;}
            }
            std::array<float,3> lo{1e30f,1e30f,1e30f},hi{-1e30f,-1e30f,-1e30f};std::array<float,2> wlo{1e30f,1e30f},whi{-1e30f,-1e30f};std::size_t n=0;
            for(const auto& v:map.geometry.vertices)if(first&&v.material==first){
                ++n;for(unsigned k=0;k<3;++k){lo[k]=std::min(lo[k],v.position[k]);hi[k]=std::max(hi[k],v.position[k]);}
                for(unsigned k=0;k<2;++k){wlo[k]=std::min(wlo[k],v.decal_uv[k]);whi[k]=std::max(whi[k],v.decal_uv[k]);}
            }
            if(n)std::cout<<"TREE_ANIMATION nearest the spawn: mesh "<<map.materials[first-1].name<<" vertices="<<n<<" bounds "<<lo[0]<<','<<lo[1]<<','<<lo[2]<<" .. "<<hi[0]<<','<<hi[1]<<','<<hi[2]
                          <<" weights z "<<wlo[0]<<".."<<whi[0]<<" w "<<wlo[1]<<".."<<whi[1]<<'\n';
        }
    }
    if(!scrolling.empty()){
        // The scrolling geometry's world bounds (a fixed camera for checks: research/UV_SCROLL_TICKER.md). Vertex material ids are one-based.
        std::vector<bool> scroll_material(map.materials.size()+1);for(auto i:scrolling)scroll_material[i+1]=true;
        std::array<float,3> lo{1e30f,1e30f,1e30f},hi{-1e30f,-1e30f,-1e30f};std::size_t n=0;
        for(const auto& v:map.geometry.vertices)if(v.material<scroll_material.size()&&scroll_material[v.material]){
            ++n;for(unsigned k=0;k<3;++k){lo[k]=std::min(lo[k],v.position[k]);hi[k]=std::max(hi[k],v.position[k]);}
        }
        std::cout<<"UV_SCROLL materials="<<scrolling.size()<<" vertices="<<n<<" bounds "<<lo[0]<<','<<lo[1]<<','<<lo[2]<<" .. "<<hi[0]<<','<<hi[1]<<','<<hi[2]
                 <<" (scrollincandescent_defaultVS uv + g_fAnimationTime.x x speed; map.vert)\n";
    }
    // The characters' `skatepark` programs read the park world's projected lightmap too (research/SHADOWS.md 10): a park world
    // without park / DMO materials loads it here (the base db.big lookup first, so an open world never scans the DLC vaults for it).
    const bool park_lightmap=park_materials>0||(park_state==0?(park_lightmap_in(db,map.name).has_value()&&park_ready()):park_state>0);
    if(park_lightmap){
        map.textures.push_back(std::move(*park_texture)); // id bank_id + 1 (bank word 41)
        lighting.projected_texture=static_cast<std::uint32_t>(bank_id+1);lighting.projected_rows={park_row0,park_row1};
        std::cout<<"NATIVE_PARK projected lightmap for characters: texture "<<bank_id+1<<" [TheProjectedLightMapManager 8280FDC0; skatepark programs]\n";
    }
    if(park_materials){
        std::cout<<"NATIVE_PARK materials="<<park_materials<<" projected_lightmap="<<bank_id+1<<" [tint, projected lightmap, CSM; world (exponential) shadow inert]\n";
        // RECOVERED (sub_828662B8 82866514..8286664C): TU3 replaces a black tint (the vector at 830BD5C0, (0, 0, 0, 1)), and the tint of
        // terrain_no_tint_models (drpepperballoncan 2C701703000305E7), with skatepark_presentation/tint[index]; the index source
        // (sub_8287E588's record +4) is not decoded, so such a piece is drawn with the tint it carries. No template has one.
        if(park_black)std::cout<<"NATIVE_PARK "<<park_black<<" black-tinted piece materials: TU3's palette substitution is not ported\n";
    }else if(dmo_default_projected){ // ==== DMOs ==== the default projected lightmap (8280FD18) in a world without a park lightmap
        map.textures.push_back(std::move(*default_projected)); // id bank_id + 1 (bank word 41)
        std::cout<<"NATIVE_DMO materials="<<dmo_default_projected<<" read the default projected lightmap (missingtexture.Texture) as texture "<<bank_id+1<<'\n';
    }
    if(dmo_default||dmo_park_only||dmo_unsupported)
        std::cout<<"NATIVE_DMO materials: "<<dmo_default<<" with `default` (dynamicobject*_defaultPS), "<<dmo_park_only<<" `skatepark` only (one m_params row), "
                 <<dmo_unsupported<<" unsupported [state-0 technique by RenderMan+0x34786 = the world's IsSkatePark; shadowWorld = the static world-shadow map]\n";
    std::cout<<"NATIVE_WORLD materials="<<selected.size()<<" input_bank="<<bank_id<<" exposure="<<globals[2][0]<<" [authored inputs; runtime exposure/probes unverified]\n";
    if(ocean_materials||ocean_reflections||ocean_unsupported)
        std::cout<<"NATIVE_OCEAN materials: "<<ocean_materials<<" ocean_defaultPS, "<<ocean_reflections<<" oceanreflection_defaultPS (blended), "<<ocean_unsupported
                 <<" unsupported [translated programs; PCA tables "<<(lighting.has_water?"loaded":"missing")<<"]\n";
    std::cout<<"NATIVE_WORLD skatepark: "<<world_skatepark<<" static world materials with a `skatepark` program [WorldPresEntity::Update 0x82791CC0: used while the world is a skate.Park]\n";
    return lighting;
}
}
