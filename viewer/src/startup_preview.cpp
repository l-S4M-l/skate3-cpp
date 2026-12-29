// Original TU3 boot and new-career presentation, then handoff to the C++ playtest.
#include "win32_window.hpp"
#include "skate3/viewer/debug_viewer.hpp" // map_available (==== world streaming ====)
#include "startup_movie.hpp"
#include "startup_fe_sound.hpp"
#include "mixmap_runtime.hpp"
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/native_profile_data_save.hpp"
#include "skate3/assets/native_profile_settings_save.hpp"
#include "skate3/assets/welcome_setup.hpp"
#include "skate3/assets/rx2_ui_textures.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/render/png_writer.hpp"
#include "skate3/viewer/startup_handoff.hpp"
#include <windows.h>
#include <Xinput.h>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cmath>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <unordered_map>
using namespace skate3;
namespace {
std::vector<std::uint8_t> read(const std::filesystem::path& path){
    std::ifstream f(path,std::ios::binary);if(!f)throw std::runtime_error("Missing original FE asset: "+path.string());
    return skate3::io::read_rest(f);
}
std::string utf8_from_wide(std::wstring_view value){
    if(value.empty())return {};
    const int length=WideCharToMultiByte(CP_UTF8,0,value.data(),static_cast<int>(value.size()),nullptr,0,nullptr,nullptr);
    if(length<=0)throw std::runtime_error("Could not encode team name as UTF-8");
    std::string result(static_cast<std::size_t>(length),'\0');
    if(WideCharToMultiByte(CP_UTF8,0,value.data(),static_cast<int>(value.size()),result.data(),length,nullptr,nullptr)!=length)throw std::runtime_error("Could not encode team name as UTF-8");
    return result;
}
struct Library {
    std::filesystem::path base;
    std::vector<assets::SkateTexture> textures;
    std::map<std::string,assets::AptFontBinding> fonts;
    std::map<std::string,assets::AptTextureBinding> buttons;
    assets::AptLocalization localization;
    std::map<std::string,std::shared_ptr<assets::AptMovieContext>> movies;
    explicit Library(std::filesystem::path root):base(std::move(root)),localization(assets::AptLocalization::parse(read(base/"english-global.bin"),read(base/"english-histogram.bin"))){
        for(const char* name:{"futuraheavy","futurashadow","futuraoverprint","futuraglow"}){
            const auto metrics=read(base/(std::string(name)+".bmpFont")),rx2=read(base/(std::string(name)+".rx2"));
            const auto meta=assets::parse_rx2(rx2);auto decoded=assets::decode_rx2_ui_textures(rx2);
            if(meta.textures.empty()||decoded.empty())throw std::runtime_error("Missing original font atlas");
            const std::string text(metrics.begin(),metrics.end());const auto at=text.find("Family:");if(at==std::string::npos)throw std::runtime_error("Missing font family");
            auto family=text.substr(at+7,text.find_first_of("\r\n",at)-at-7);family.erase(0,family.find_first_not_of(' '));
            fonts.emplace(family,assets::AptFontBinding{assets::parse_apt_bitmap_font(metrics),{static_cast<std::uint32_t>(textures.size()),meta.textures.front().width,meta.textures.front().height}});
            textures.insert(textures.end(),std::make_move_iterator(decoded.begin()),std::make_move_iterator(decoded.end()));
        }
    }
    void load_buttons(){
        const auto bytes=read(base/"buttons.rx2");const auto meta=assets::parse_rx2(bytes);auto decoded=assets::decode_rx2_ui_textures(bytes);
        if(meta.textures.size()!=decoded.size())throw std::runtime_error("Incomplete original button textures");
        for(std::size_t i=0;i<decoded.size();++i){const auto name=std::filesystem::path(meta.textures[i].name).filename().string();buttons.emplace(name,assets::AptTextureBinding{static_cast<std::uint32_t>(textures.size()),decoded[i].width,decoded[i].height});textures.push_back(std::move(decoded[i]));}
        if(!buttons.contains("button_Start.Texture"))throw std::runtime_error("Original Start button glyph is missing");
    }
    assets::AptTextureBinding load_image(std::span<const std::uint8_t> bytes){
        const auto decoded=assets::decode_rx2_ui_textures(bytes);
        if(decoded.empty())throw std::runtime_error("Original logo RX2 has no decodable UI texture");
        const assets::AptTextureBinding binding{static_cast<std::uint32_t>(textures.size()),decoded.front().width,decoded.front().height};
        textures.insert(textures.end(),decoded.begin(),decoded.end());return binding;
    }
    assets::AptTextureBinding load_image_file(const std::filesystem::path& path){const auto bytes=read(path);return load_image(bytes);}
    assets::AptTextureBinding load_image_archive(const assets::BigArchive& archive,std::string_view path){
        const auto* entry=archive.find(path);if(!entry)throw std::runtime_error("Owned FE archive is missing "+std::string(path));
        const auto bytes=archive.read(*entry);return load_image(bytes);
    }
    std::shared_ptr<assets::AptMovieContext> load(std::string key){
        std::replace(key.begin(),key.end(),'\\','/');auto relative=std::filesystem::path(key);relative.replace_extension();key=relative.generic_string();
        if(movies.contains(key))return movies.at(key);
        auto file=base/"authored"/relative;file.replace_extension(".apt");auto constants=file;constants.replace_extension(".const");
        auto movie=std::make_shared<assets::AptMovieContext>();
        try{movie->asset=std::make_shared<assets::AptAsset>(assets::parse_apt(read(file),read(constants),file.string()));}
        catch(const std::exception& error){throw std::runtime_error("Could not load startup APT "+file.string()+": "+error.what());}
        auto geometry=file;geometry.replace_extension(".geo");movie->geometry=std::make_shared<assets::AptGeometry>(assets::parse_apt_geo(read(geometry)));
        movie->fonts=fonts;movie->fallback_font="Futura Std Medium";movie->localization=&localization;movies.emplace(key,movie);
        auto image=file;image.replace_extension(".rx2");
        if(std::filesystem::is_regular_file(image)){
            const auto data=read(image);const auto meta=assets::parse_rx2(data);auto decoded=assets::decode_rx2_ui_textures(data);const auto first=static_cast<std::uint32_t>(textures.size());
            for(std::size_t i=0;i<meta.textures.size()&&i<decoded.size();++i){auto name=std::filesystem::path(meta.textures[i].name).filename().string();const auto dot=name.find(".Texture");if(dot==std::string::npos)continue;movie->texture_slots[std::stoi(name.substr(0,dot))]={first+static_cast<std::uint32_t>(i),decoded[i].width,decoded[i].height};}
            textures.insert(textures.end(),std::make_move_iterator(decoded.begin()),std::make_move_iterator(decoded.end()));
        }
        for(const auto& imported:movie->asset->imports){auto child=load(imported.file);const auto symbol=std::find_if(child->asset->exports.begin(),child->asset->exports.end(),[&](const auto& e){return e.name==imported.name;});if(symbol==child->asset->exports.end())throw std::runtime_error("Missing original APT import: "+imported.name);movie->imports[imported.character_id]={child,symbol->character_id};}
        return movie;
    }
};
struct TeamLogo { std::string name; std::uint64_t asset_id{}; };
constexpr std::uint32_t startup_team_identity_version=1;
std::uint32_t startup_crc32(std::span<const std::uint8_t> bytes){
    std::uint32_t crc=0xffffffffu;
    for(const auto byte:bytes){crc^=byte;for(int bit=0;bit<8;++bit)crc=(crc>>1)^(0xedb88320u&static_cast<std::uint32_t>(-static_cast<std::int32_t>(crc&1u)));}
    return ~crc;
}
std::uint32_t startup_be32(std::span<const std::uint8_t> bytes,std::size_t at){
    if(at>bytes.size()||bytes.size()-at<4)throw std::runtime_error("Truncated startup team identity sidecar");
    return (std::uint32_t(bytes[at])<<24)|(std::uint32_t(bytes[at+1])<<16)|(std::uint32_t(bytes[at+2])<<8)|bytes[at+3];
}
std::uint64_t startup_be64(std::span<const std::uint8_t> bytes,std::size_t at){return (std::uint64_t(startup_be32(bytes,at))<<32)|startup_be32(bytes,at+4);}
void startup_put_be32(std::vector<std::uint8_t>& bytes,std::uint32_t value){for(int shift=24;shift>=0;shift-=8)bytes.push_back(static_cast<std::uint8_t>(value>>shift));}
void startup_put_be64(std::vector<std::uint8_t>& bytes,std::uint64_t value){startup_put_be32(bytes,static_cast<std::uint32_t>(value>>32));startup_put_be32(bytes,static_cast<std::uint32_t>(value));}
bool startup_text_char(wchar_t ch){return ch>=0x20&&ch<=0x7e;}
bool startup_name_valid(std::wstring_view value){return !value.empty()&&std::any_of(value.begin(),value.end(),[](wchar_t ch){return ch!=L' ';})&&std::all_of(value.begin(),value.end(),startup_text_char);}
bool startup_profile_name_char(wchar_t ch){return (ch>=L'a'&&ch<=L'z')||(ch>=L'A'&&ch<=L'Z')||(ch>=L'0'&&ch<=L'9')||ch==L' ';}
bool startup_profile_name_valid(std::wstring_view value){return !value.empty()&&std::any_of(value.begin(),value.end(),[](wchar_t ch){return ch!=L' ';})&&std::all_of(value.begin(),value.end(),startup_profile_name_char);}
struct Host:assets::AptHost {
    bool edge_offset=false,intro_complete=false,outro_complete=false;std::set<std::string> callbacks;std::vector<std::string> sounds;
    const std::map<std::string,assets::AptTextureBinding>* buttons=nullptr;
    const std::vector<TeamLogo>* team_logos=nullptr;
    std::unordered_map<std::uint64_t,assets::AptTextureBinding> logo_textures;
    std::unordered_map<std::string,const assets::AptTextureBinding*> image_slots;
    std::string team_name,profile_name;
    std::filesystem::path profile_save_path;
    assets::NativeProfileDataChunk profile_data;
    std::filesystem::path settings_save_path,team_identity_path;
    assets::NativeProfileSettingsChunk settings_data;
    std::uint64_t team_logo_id{};
    bool team_identity_loaded=false,settings_loaded=false;
    std::size_t selected_logo=0,next_image_index=0;
    int first_team_action=-1;
    std::optional<viewer::StartupEditorHandoff> editor_handoff;
    bool logo_confirmed=false,logo_reported=false,first_team_active=false,profile_name_requested=false;
    bool challenge101_fe_popped=false;
    void load_profile_data(const std::filesystem::path& path){
        profile_save_path=path;
        if(!std::filesystem::exists(profile_save_path))return;
        std::ifstream input(profile_save_path,std::ios::binary);
        if(!input)throw std::runtime_error("Could not read startup profile data component: "+profile_save_path.string());
        std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(input),{}};
        profile_data=assets::decode_native_profile_data_chunk(bytes);
        if(profile_data.opaque_words_68_74[1]&4u){
            const auto end=std::find(profile_data.profile_name.begin(),profile_data.profile_name.end(),0);
            profile_name.assign(profile_data.profile_name.begin(),end);
        }
    }
    void load_settings(const std::filesystem::path& path){
        settings_save_path=path;
        if(!std::filesystem::exists(settings_save_path))return;
        std::ifstream input(settings_save_path,std::ios::binary);
        if(!input)throw std::runtime_error("Could not read startup settings component: "+settings_save_path.string());
        std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(input),{}};
        settings_data=assets::decode_native_profile_settings_chunk(bytes);
        if(settings_data.difficulty<0||settings_data.difficulty>2||settings_data.camera_height<0||settings_data.camera_height>1)
            throw std::runtime_error("Startup settings component has difficulty/camera values outside native ranges");
        settings_loaded=true;
    }
    void load_team_identity(const std::filesystem::path& path){
        team_identity_path=path;
        if(!std::filesystem::exists(team_identity_path))return;
        std::ifstream input(team_identity_path,std::ios::binary);
        if(!input)throw std::runtime_error("Could not read startup team identity sidecar: "+team_identity_path.string());
        std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(input),{}};
        constexpr std::size_t record_size=41;
        if(bytes.size()!=record_size||std::string_view(reinterpret_cast<const char*>(bytes.data()),4)!="S3TI"||startup_be32(bytes,4)!=startup_team_identity_version||bytes[8]==0||bytes[8]>16||bytes[9]!=0||bytes[10]!=0||bytes[11]!=0||startup_be32(bytes,37)!=startup_crc32(std::span<const std::uint8_t>(bytes).first(37)))
            throw std::runtime_error("Startup team identity sidecar is corrupt or unsupported; refusing replacement");
        const auto length=bytes[8];
        if(bytes[12+length]!=0||std::any_of(bytes.begin()+12,bytes.begin()+12+length,[](std::uint8_t c){return c<0x20||c>0x7e;}))
            throw std::runtime_error("Startup team identity sidecar has an invalid team name");
        team_name.assign(reinterpret_cast<const char*>(bytes.data()+12),length);
        team_logo_id=startup_be64(bytes,29);
        if(team_logo_id&&team_logos&&std::none_of(team_logos->begin(),team_logos->end(),[&](const TeamLogo& logo){return logo.asset_id==team_logo_id;})){
            std::cout<<"TEAM_IDENTITY_LOGO_UNAVAILABLE id="<<team_logo_id<<"; keeping team name and reopening the native logo picker\n";
            team_logo_id=0;
        }
        team_identity_loaded=true;
    }
    void save_team_identity(std::string_view name,std::uint64_t logo_id){
        if(name.empty()||name.size()>16||std::any_of(name.begin(),name.end(),[](unsigned char c){return c<0x20||c>0x7e;}))throw std::runtime_error("Team name is outside the current 1..16 ASCII host adapter range");
        if(logo_id&&(!team_logos||std::none_of(team_logos->begin(),team_logos->end(),[&](const TeamLogo& logo){return logo.asset_id==logo_id;})))throw std::runtime_error("Selected team logo ID is not one of the original retail choices");
        std::vector<std::uint8_t> bytes;bytes.reserve(41);bytes.insert(bytes.end(),{'S','3','T','I'});startup_put_be32(bytes,startup_team_identity_version);bytes.push_back(static_cast<std::uint8_t>(name.size()));bytes.insert(bytes.end(),3,0);
        std::array<std::uint8_t,17> fixed_name{};std::copy(name.begin(),name.end(),fixed_name.begin());bytes.insert(bytes.end(),fixed_name.begin(),fixed_name.end());startup_put_be64(bytes,logo_id);startup_put_be32(bytes,startup_crc32(bytes));
        if(bytes.size()!=41)throw std::logic_error("Startup team identity encoder size mismatch");
        const auto temporary=std::filesystem::path(team_identity_path.wstring()+L".tmp");
        if(!team_identity_path.parent_path().empty())std::filesystem::create_directories(team_identity_path.parent_path());
        {std::ofstream output(temporary,std::ios::binary|std::ios::trunc);if(!output)throw std::runtime_error("Could not create startup team identity sidecar: "+temporary.string());output.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));output.flush();if(!output)throw std::runtime_error("Could not write startup team identity sidecar: "+temporary.string());}
        if(!MoveFileExW(temporary.c_str(),team_identity_path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){const auto error=GetLastError();std::filesystem::remove(temporary);throw std::runtime_error("Could not atomically replace startup team identity sidecar (Windows error "+std::to_string(error)+")");}
        team_name.assign(name);team_logo_id=logo_id;team_identity_loaded=true;
        std::cout<<"TEAM_IDENTITY_SAVED name="<<team_name<<" logo_id="<<team_logo_id<<" path="<<team_identity_path.string()<<'\n';
    }
    void save_welcome_settings(int difficulty,int camera_height){
        if(difficulty<0||difficulty>2||camera_height<0||camera_height>1)throw std::runtime_error("Welcome choice outside native range");
        settings_data.difficulty=difficulty;settings_data.camera_height=camera_height;
        const auto bytes=assets::encode_native_profile_settings_chunk(settings_data);
        const auto temporary=std::filesystem::path(settings_save_path.wstring()+L".tmp");
        if(!settings_save_path.parent_path().empty())std::filesystem::create_directories(settings_save_path.parent_path());
        {
            std::ofstream output(temporary,std::ios::binary|std::ios::trunc);
            if(!output)throw std::runtime_error("Could not create startup settings component: "+temporary.string());
            output.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
            output.flush();
            if(!output)throw std::runtime_error("Could not write startup settings component: "+temporary.string());
        }
        if(!MoveFileExW(temporary.c_str(),settings_save_path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
            const auto error=GetLastError();std::filesystem::remove(temporary);
            throw std::runtime_error("Could not atomically replace startup settings component (Windows error "+std::to_string(error)+")");
        }
        std::cout<<"WELCOME_SETTINGS_SAVED difficulty="<<difficulty<<" camera_height="<<camera_height<<" path="<<settings_save_path.string()<<'\n';
    }
    void save_profile_name(std::string_view name){
        if(name.size()>31)throw std::runtime_error("Profile name exceeds native 31-byte limit");
        profile_data.profile_name.fill(0);
        std::copy(name.begin(),name.end(),profile_data.profile_name.begin());
        profile_data.opaque_words_68_74[1]|=4u; // ProfileBackEnd::SetProfileName sets +0x6C bit 2.
        const auto bytes=assets::encode_native_profile_data_chunk(profile_data);
        const auto temporary=std::filesystem::path(profile_save_path.wstring()+L".tmp");
        if(!profile_save_path.parent_path().empty())std::filesystem::create_directories(profile_save_path.parent_path());
        {
            std::ofstream output(temporary,std::ios::binary|std::ios::trunc);
            if(!output)throw std::runtime_error("Could not create startup profile data component: "+temporary.string());
            output.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
            output.flush();
            if(!output)throw std::runtime_error("Could not write startup profile data component: "+temporary.string());
        }
        if(!MoveFileExW(temporary.c_str(),profile_save_path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
            const auto error=GetLastError();std::filesystem::remove(temporary);
            throw std::runtime_error("Could not atomically replace startup profile data component (Windows error "+std::to_string(error)+")");
        }
        profile_name.assign(name);
    }
    const assets::AptTextureBinding* image_texture(std::string_view name)const override{
        if(const auto image=image_slots.find(std::string(name));image!=image_slots.end())return image->second;
        if(buttons){const auto i=buttons->find(std::string(name));if(i!=buttons->end()){
            return &i->second;
        }}
        return nullptr;
    }
    assets::AptValue global(std::string_view name)override{
        // Symbolic platform identities preserve the authored Xbox/PS3 comparison;
        // these are HOST symbols, not guessed numeric platform enum values.
        if(name=="PlatformCurrent")return assets::AptValue::of("Xbox360");
        if(name=="Platform_PS3")return assets::AptValue::of("PS3");
        if(name=="Screen_EdgeOffset")return assets::AptValue::of(edge_offset);
        if(name=="AptUp")return assets::AptValue::of(12);
        if(name=="AptDown")return assets::AptValue::of(13);
        if(name=="AptLeft")return assets::AptValue::of(14);
        if(name=="AptRight")return assets::AptValue::of(15);
        if(name=="AptNext")return assets::AptValue::of(2);
        if(name=="AptPrevious")return assets::AptValue::of(3);
        if(name=="ScreenManager"||name=="Game"||name=="Audio"||name=="TeamManagement"||name=="Mission")return assets::AptValue::path("_global."+std::string(name));
        // TU3 resolves FE_SOUND_* natively (no such string in the image); keep the authored name
        // as a HOST symbol and map it to its `fe` record when played.
        if(name.starts_with("FE_SOUND_"))return assets::AptValue::of(std::string(name));
        return {};
    }
    void capture_first_team_selection(std::span<const assets::AptValue> args){
        if(!first_team_active||args.size()<3)return;
        const auto value=args[1].to_number();
        if(!std::isfinite(value)||value<0||value>2||value!=std::floor(value))return;
        first_team_action=static_cast<int>(value);
        profile_name_requested=true;
    }
    void call(const assets::AptValue& object,std::string_view method,std::span<const assets::AptValue> args)override{
        if(object.text=="_global.ScreenManager"){if(method=="IntroComplete")intro_complete=true;if(method=="OutroComplete")outro_complete=true;}
        if(object.text=="_global.Game"&&method=="OnMenuSelect")capture_first_team_selection(args);
        if(object.text=="_global.Audio"&&method=="PlaySound"&&!args.empty())sounds.push_back(args[0].to_string());
        auto event=object.text+"."+std::string(method);
        if(object.text=="_global.Audio"){event+="(";for(std::size_t i=0;i<args.size();++i)event+=(i?",":"")+args[i].to_string();event+=")";}
        if(callbacks.insert(event).second)std::cout<<"APT_CALLBACK "<<event<<'\n';
    }
    assets::AptValue invoke(const assets::AptValue& object,std::string_view method,std::span<const assets::AptValue> args)override{
        auto arg=[&](std::size_t index){return index<args.size()?args[index]:assets::AptValue{};};
        if(object.text=="_global.Mission"&&method=="GetChallenge101DescriptionString"){
            std::cout<<"APT_MISSION GetChallenge101DescriptionString english_global=0x2353962A\n";
            return assets::AptValue::of("With Coach Frank's signature method, you're gonna learn how to push to get speed, turn and carve, and adjust your speed by powersliding. Man, I love powerslidin'.");
        }
        if(object.text=="_global.TeamManagement"){
            if(method=="GetNumTeamLogos")return assets::AptValue::of(static_cast<int>(team_logos?team_logos->size():0));
            if(method=="GetLogoAssetID"){
                const auto index=arg(0).to_number();
                if(!team_logos||team_logos->empty()||index<0||index>=team_logos->size()||index!=std::floor(index))return assets::AptValue::of(team_logos&&!team_logos->empty()?std::to_string(team_logos->front().asset_id):std::string("0"));
                return assets::AptValue::of(std::to_string((*team_logos)[static_cast<std::size_t>(index)].asset_id));
            }
            if(method=="GetTeamData"){
                const auto logo=team_logos&&!team_logos->empty()?(*team_logos)[std::min(selected_logo,team_logos->size()-1)].asset_id:0;
                // Native GetTeamData returns [memberCount, teamName, logoId,
                // ...memberAssetIds]. A new team has no roster entries yet.
                return assets::AptValue::of(assets::AptScript::make_array({assets::AptValue::of(0),assets::AptValue::of(team_name),assets::AptValue::of(std::to_string(logo))}));
            }
            if(method=="GetNewTeamState")return assets::AptValue::of(0);
            if(method=="SelectLogo"){
                const auto index=arg(0).to_number();
                if(team_logos&&!team_logos->empty()&&index>=0&&index<team_logos->size()&&index==std::floor(index))selected_logo=static_cast<std::size_t>(index);
                // Retail calls SelectLogo(index, true) while refreshing the live preview,
                // then SelectLogo(index, false) for AptNext; the latter pops FE state 0x3F.
                if(!arg(1).to_boolean())logo_confirmed=true;
                return {};
            }
        }
        if(object.text=="_global.Game"){
            if(method=="GetProfileName")return assets::AptValue::of(profile_name.empty()?std::string("#"):std::string("#")+profile_name);
            if(method=="OnMenuSelect"){capture_first_team_selection(args);return {};}
            if(method=="ImageRenderer_ReserveNextFreeIndex")return assets::AptValue::of(static_cast<double>(next_image_index++));
            if(method=="ImageRenderer_LoadAsset"||method=="ImageRenderer_LoadAssetByName"||method=="ImageRenderer_Load"){
                const auto name=arg(0).to_string();const auto index=assets::AptScript::number_to_string(arg(1).to_number());
                if(name.empty())return {};
                if(team_logos){
                    const auto logo=std::find_if(team_logos->begin(),team_logos->end(),[&](const TeamLogo& item){return std::to_string(item.asset_id)==name;});
                    if(logo!=team_logos->end()){
                        if(const auto texture=logo_textures.find(logo->asset_id);texture!=logo_textures.end()){image_slots[index]=&texture->second;if(callbacks.insert("bound image "+index+"="+name).second)std::cout<<"APT_IMAGE_BOUND index="<<index<<" logo="<<logo->name<<" asset_id="<<name<<" slot="<<texture->second.slot<<'\n';}
                        else std::cout<<"APT_IMAGE_UNAVAILABLE logo="<<logo->name<<" asset_id="<<name<<'\n';
                    }else if(callbacks.insert("missing image asset "+name).second)std::cout<<"APT_IMAGE_UNAVAILABLE asset="<<name<<'\n';
                }
                return {};
            }
            if(method=="ImageRenderer_Unload"||method=="ImageRenderer_FreeImageIndex"){
                image_slots.erase(assets::AptScript::number_to_string(arg(0).to_number()));return {};
            }
            if(method=="OnMenuGetItemEnabled")return assets::AptValue::of(true);
            if(method=="ImageRenderer_LockAspectRatio"||method=="OnMenuHilight")return {};
        }
        return AptHost::invoke(object,method,args);
    }
};
}
int main(int argc,char** argv){try{
    viewer::audio::hidden_runs_discard_audio(argc,argv); // a --hidden run never reaches the speakers (audio_device.hpp)
    std::cout<<std::unitbuf;
    // ==== dev setup ==== this tool's own saves and decoded sounds: local/ (git-ignored, research/DEV_SETUP.md)
    const auto private_root=std::filesystem::current_path()/"local";
    std::filesystem::path root="work/retail-ui",screenshot,data="../data",fe_audio=private_root/"startup-audio"/"sk8_menu",fe_wav,profile_save=private_root/"startup-profile-data.chunk",settings_save=private_root/"startup-profile-settings.chunk",team_save=private_root/"startup-team-identity.chunk",career_save=private_root/"startup-career-progress.s3host";
    std::string preview;unsigned frames=0,ticks=0;double limit_seconds=0;int state=1,test_start_ms=-1,test_movie_skip_ms=-1;bool validation=false,freeze=false,edge=false,mute=false,fixed=false,hidden=false,test_coach_input=false,test_coach_yes=false,test_coach_no=false,test_coach_intro_movie=false,test_skate101_continue=false,test_skip_all_movies=false,test_setup_to_editor=false,test_reload_setup=false,test_welcome_camera_preview=false,test_team_logo_preview=false,test_team_logo_direct=false,test_profile_name_direct=false;float master_volume=0.02f;
    for(int i=1;i<argc;++i){const std::string arg=argv[i];auto next=[&](){if(++i>=argc)throw std::runtime_error("Missing argument for "+arg);return std::string(argv[i]);};
        if(arg=="--seconds")limit_seconds=std::stod(next());else if(arg=="--frames")frames=static_cast<unsigned>(std::stoul(next()));else if(arg=="--ticks")ticks=static_cast<unsigned>(std::stoul(next()));else if(arg=="--screenshot")screenshot=next();else if(arg=="--assets")root=next();else if(arg=="--game-data")data=next();else if(arg=="--profile-save")profile_save=next();else if(arg=="--settings-save")settings_save=next();else if(arg=="--team-save")team_save=next();else if(arg=="--career-progress-save")career_save=next();else if(arg=="--movie")preview=next();else if(arg=="--state")state=std::stoi(next());else if(arg=="--validation")validation=true;else if(arg=="--freeze")freeze=true;else if(arg=="--edge-offset")edge=true;else if(arg=="--mute")mute=true;else if(arg=="--hidden")hidden=true;else if(arg=="--fixed-step")fixed=true;else if(arg=="--test-start-ms")test_start_ms=std::stoi(next());else if(arg=="--test-movie-skip-ms")test_movie_skip_ms=std::stoi(next());else if(arg=="--test-coach-input")test_coach_input=true;else if(arg=="--test-coach-yes")test_coach_yes=true;else if(arg=="--test-coach-no")test_coach_no=true;else if(arg=="--test-coach-intro-movie")test_coach_intro_movie=true;else if(arg=="--test-skate101-continue")test_skate101_continue=true;else if(arg=="--test-skip-all-movies")test_skip_all_movies=true;else if(arg=="--test-welcome-camera-preview"){test_welcome_camera_preview=true;test_setup_to_editor=true;test_coach_yes=true;test_skate101_continue=true;test_skip_all_movies=true;if(test_start_ms<0)test_start_ms=2000;}else if(arg=="--test-team-logo-screen"){test_team_logo_preview=true;test_setup_to_editor=true;test_coach_yes=true;test_skate101_continue=true;test_skip_all_movies=true;if(test_start_ms<0)test_start_ms=2000;}else if(arg=="--test-team-logo-screen-direct"){test_team_logo_preview=true;test_team_logo_direct=true;}else if(arg=="--test-profile-name-direct")test_profile_name_direct=true;else if(arg=="--test-setup-to-editor"){test_setup_to_editor=true;test_coach_yes=true;test_skate101_continue=true;test_skip_all_movies=true;if(test_start_ms<0)test_start_ms=2000;}else if(arg=="--test-reload-setup")test_reload_setup=true;else if(arg=="--fe-audio")fe_audio=next();else if(arg=="--fe-sound-wav")fe_wav=next();else if(arg=="--volume")master_volume=std::stof(next());else if(arg=="--help"){std::cout<<"VIEW_STARTUP: native ESRB / EA-Black Box / press-start. Enter or controller Start; Escape closes.\n--movie pressstart|esrb|welcomescreen|coachfrank|skate101: authored screen diagnostic\n--mute --hidden --validation --frames N --ticks N --freeze --screenshot PATH\n--profile-save PATH: host profile-data component path (default Documents/Codex/private/startup-profile-data.chunk; not a retail profile container)\n--settings-save PATH: host settings component path (default Documents/Codex/private/startup-profile-settings.chunk; not a retail profile container)\n--team-save PATH: host team identity sidecar (default Documents/Codex/private/startup-team-identity.chunk; not a retail save container)\n--career-progress-save PATH: host CareerProgression snapshot sidecar passed to the Deck/Skater playtest; not a retail save\n--fixed-step: 16ms diagnostic clock, requires --mute; --test-start-ms N: diagnostic Start gesture after N ms at press-start.\n--test-movie-skip-ms N: inject one diagnostic A-skip after this many eligible movie milliseconds. --test-skip-all-movies: headless diagnostic A-skip at each authored interrupt threshold. --test-welcome-camera-preview: headless full boot to the camera-choice screen and hold it for screenshot inspection. --test-team-logo-screen: headless full startup checking all four logo-grid directions and selection, launching the Deck/Skater playtest. --test-team-logo-screen-direct: render only the authored logo picker for headless screen checks. --test-profile-name-direct: render the original profile-name popup with a centered diagnostic name. --test-coach-input: send Down then Select to CoachFrank after 120 ms each. --test-coach-yes: select the default Yes item in the actual boot flow. --test-coach-no: hidden full setup route that selects No and continues through team/profile names to the editor handoff. --test-coach-intro-movie: diagnostic jump to Coach Frank's intro movie. --test-skate101-continue: diagnostic A/Continue in Skate 101 preview. --test-setup-to-editor: headless fresh-setup route with test names and original menu input through the Play Skate 3 route into the Deck/Skater playtest. --test-reload-setup: assert the known synthetic profile/team/settings sidecars loaded.\n--fe-audio DIR: decoded sk8_menu samples (tools/prepare_startup_audio.py; default Documents/Codex/private/startup-audio/sk8_menu)\n--fe-sound-wav PATH: also write each rendered front-end sound (5.1 PCM16) for comparison.\n--volume N: master game audio gain 0..1 (default 0.02).\n";return 0;}else throw std::runtime_error("Unknown startup argument: "+arg);
    }
    if(test_coach_no){test_setup_to_editor=true;test_coach_yes=false;test_coach_input=true;test_skip_all_movies=true;if(test_start_ms<0)test_start_ms=2000;}
    if(fixed&&!mute)throw std::runtime_error("--fixed-step requires --mute (diagnostic clock)");
    if(!std::isfinite(master_volume)||master_volume<0.f||master_volume>1.f)throw std::runtime_error("--volume must be within 0..1");
    std::cout<<"MASTER_VOLUME "<<master_volume<<" (0..1)\n";
    if(!screenshot.empty()&&!frames)frames=120;
    if(!preview.empty()&&preview!="pressstart"&&preview!="esrb"&&preview!="welcomescreen"&&preview!="coachfrank"&&preview!="skate101")throw std::runtime_error("Unknown original authored screen");
    Library library(root);library.load_buttons();
    auto legal=library.load("source/screens/bootflow/esrb"),press=library.load("source/screens/bootflow/pressstart");
    auto context=preview.empty()?legal:library.load(preview=="skate101"?"source/screens/tutorials/skate101":"source/screens/bootflow/"+preview);
    std::shared_ptr<assets::AptMovieContext> coach_context,welcome_context,movie_skip_context,tutorial_context,name_entry_context;
    if(preview.empty()){coach_context=library.load("source/screens/bootflow/coachfrank");welcome_context=library.load("source/screens/bootflow/welcomescreen");movie_skip_context=library.load("source/screens/main/fmv_popup");tutorial_context=library.load("source/screens/tutorials/skate101");name_entry_context=library.load("source/screens/popup/sk8popup");}
    std::unique_ptr<viewer::StartupMovie> movie,career_movie,coach_intro_movie,camera_low_movie,camera_high_movie;
    float interrupt_ms=0,career_interrupt_ms=0,coach_intro_interrupt_ms=0;
    const auto movie_slot=static_cast<std::uint32_t>(library.textures.size());
    const auto career_movie_slot=movie_slot+1;
    const auto coach_intro_movie_slot=movie_slot+2;
    std::uint32_t camera_low_slot=0,camera_high_slot=0;
    assets::AptTextureBinding camera_low_texture{},camera_high_texture{};
    const auto db_shared=assets::shared_attrib_database(data/"big/db.big");const auto& db=*db_shared;
    float fe_mixmap_gain=14568.f/32767.f;
    const auto mixmap_path=data/"audio/MixMapSK8.mxb";
    if(std::filesystem::is_regular_file(mixmap_path)){
        try{
            auto mixmap=viewer::audio::MixMapRuntime::from_bytes(read(mixmap_path));
            for(std::size_t input=1;input<=4;++input)mixmap.set_input(viewer::audio::mixmap_keys::master,input,32767);
            for(int frame=0;frame<5;++frame)mixmap.tick(1.f/60.f);
            fe_mixmap_gain=static_cast<float>(mixmap.level(viewer::audio::mixmap_keys::master,0))/32767.f;
            std::cout<<"FE_MIXMAP ready file="<<mixmap_path.string()<<" master="<<mixmap.level(viewer::audio::mixmap_keys::master,0)<<'\n';
        }catch(const std::exception& e){std::cerr<<"FE_MIXMAP unavailable: "<<e.what()<<" (using recovered free-skate master default)\n";}
    }else std::cout<<"FE_MIXMAP unavailable: "<<mixmap_path.string()<<" (using recovered free-skate master default)\n";
    std::unique_ptr<viewer::FrontendSound> fe_sound;
    if(std::filesystem::is_directory(fe_audio))fe_sound=std::make_unique<viewer::FrontendSound>(data/"audio/audiofiles.big",fe_audio);
    else std::cout<<"FE_SOUND_UNAVAILABLE decoded sk8_menu samples missing at "<<fe_audio.string()<<" (tools/prepare_startup_audio.py); front-end sounds stay silent\n";
    // sub_824955B8: an `fe` record's +8 sk8_menu sound (>=1 plays) at its +4 level (>0 plays).
    // Master volume word: free-skate MixMap output 0 (loaded from the retail graph when available).
    auto play_record=[&](const std::string& record){
        const auto* c=db.find_collection("fe",record);
        if(!c){std::cout<<"FE_SOUND_NO_RECORD "<<record<<'\n';return;}
        const auto id=db.resolve_field(*c,0x8FCC7EF9B9208858ull),level=db.resolve_field(*c,0x875BA75341DC8391ull);
        if(!id||!id->value||!level||!level->value)throw std::runtime_error("fe record without sound id/level: "+record);
        const auto sound=id->value->as_int32();const float gain=level->value->as_float();
        if(sound<1||gain<=0.f){std::cout<<"FE_SOUND_SILENT "<<record<<'\n';return;}
        if(!fe_sound)return;
        const auto seconds=fe_sound->render(static_cast<std::uint32_t>(sound),gain*fe_mixmap_gain*master_volume);
        int peak=0;for(auto s:fe_sound->pcm())peak=std::max(peak,std::abs(int(s)));
        std::cout<<"FE_SOUND "<<record<<" sk8_menu="<<sound<<" level="<<gain<<" seconds="<<seconds<<" peak="<<peak<<'\n';
        if(!fe_wav.empty()){auto file=fe_wav;file.replace_filename(fe_wav.stem().string()+"_"+record+fe_wav.extension().string());std::ofstream w(file,std::ios::binary);const auto& p=fe_sound->pcm();const std::uint32_t bytes=static_cast<std::uint32_t>(p.size()*2);
            auto u32=[&](std::uint32_t v){w.write(reinterpret_cast<const char*>(&v),4);};auto u16=[&](std::uint16_t v){w.write(reinterpret_cast<const char*>(&v),2);};
            w.write("RIFF",4);u32(36+bytes);w.write("WAVEfmt ",8);u32(16);u16(1);u16(6);u32(48000);u32(48000*12);u16(12);u16(16);w.write("data",4);u32(bytes);w.write(reinterpret_cast<const char*>(p.data()),bytes);}
        if(!mute)fe_sound->play();
    };
    auto play_fe=[&](const std::string& constant){
        if(!constant.starts_with("FE_SOUND_")){std::cout<<"FE_SOUND_IGNORED "<<constant<<'\n';return;}
        auto record=constant.substr(9);std::transform(record.begin(),record.end(),record.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
        play_record(record);
    };
    // Press-start ambience: zone 5EADF1818A721AF9 of class 656AAE7BB40F6C7F (see AmbienceBed).
    std::unique_ptr<viewer::AmbienceBed> bed;
    if(const auto* zone=db.find_collection(0x656AAE7BB40F6C7Full,0x5EADF1818A721AF9ull)){
        auto value=[&](std::uint64_t key){const auto v=db.resolve_field(*zone,key);if(!v||!v->value)throw std::runtime_error("Press-start ambience zone field missing");return v->value;};
        const auto number=value(0x4042D2F96C4E4B8Cull)->as_int32();const float volume=value(assets::attrib_hash64("volume"))->as_float();
        const float time_a=value(0x17C3EB9C543E1210ull)->as_float(),time_b=value(0x2E2ABEBF53F107ECull)->as_float();
        if(number!=23)throw std::runtime_error("Press-start ambience zone does not name bed 23");
        const auto path=fe_audio.parent_path()/"ambience"/"23_Press_start_screen.wav";
        if(std::filesystem::is_regular_file(path)){bed=std::make_unique<viewer::AmbienceBed>(path,volume*master_volume,time_b,time_a);
            std::cout<<"AMBIENCE_ZONE press-start bed=23 volume="<<volume<<" fade_in="<<time_b<<" fade_out="<<time_a<<" seconds="<<bed->seconds()<<'\n';}
        else std::cout<<"AMBIENCE_UNAVAILABLE "<<path.string()<<" (tools/prepare_startup_audio.py)\n";
    }else throw std::runtime_error("Original press-start ambience zone is missing");
    if(preview.empty()&&!test_team_logo_direct&&!test_profile_name_direct){
        auto load_movie=[&](const char* record){
            const auto* config=db.find_collection("fe_movie",record);
            if(!config)throw std::runtime_error(std::string("Original fe_movie/")+record+" is missing");
            auto field=[&](std::uint64_t key)->const assets::AttribValue&{const auto v=db.resolve_field(*config,key);if(!v||!v->value)throw std::runtime_error("Missing original boot movie field");return *v->value;};
            const auto name=field(0x1971fb20f9154669ull).text();const auto folder=field(0xc4b18d4b2056ccf1ull).text();const auto volume=field(0x4d518fdebf91b7feull).as_float();const auto interrupt=field(0x0ac11eda5b6e4e50ull).as_float();
            auto film=std::make_unique<viewer::StartupMovie>(data/folder/(name+"_english_ntsc.vp6"),mute,volume*master_volume);
            library.textures.push_back(film->frame);
            std::cout<<"BOOT_CONFIG "<<record<<'='<<name<<" frames="<<film->frame_count()<<" seconds="<<film->duration()<<" volume="<<volume<<" audio_seconds="<<film->audio_duration()<<" interrupt_ms="<<interrupt<<'\n';
            return std::pair<std::unique_ptr<viewer::StartupMovie>,float>{std::move(film),interrupt};
        };
        auto ea=load_movie("ea_intro");movie=std::move(ea.first);interrupt_ms=ea.second;
        auto intro=load_movie("intro_movie");career_movie=std::move(intro.first);career_interrupt_ms=intro.second;
        auto coach_intro=load_movie("coach_frank_intro");coach_intro_movie=std::move(coach_intro.first);coach_intro_interrupt_ms=coach_intro.second;
        camera_low_movie=std::make_unique<viewer::StartupMovie>(data/"movies"/"cameraLow_english_ntsc.vp6",true,0.f);
        camera_low_slot=static_cast<std::uint32_t>(library.textures.size());
        camera_low_texture={camera_low_slot,camera_low_movie->frame.width,camera_low_movie->frame.height};
        library.textures.push_back(camera_low_movie->frame);
        camera_high_movie=std::make_unique<viewer::StartupMovie>(data/"movies"/"cameraHigh_english_ntsc.vp6",true,0.f);
        camera_high_slot=static_cast<std::uint32_t>(library.textures.size());
        camera_high_texture={camera_high_slot,camera_high_movie->frame.width,camera_high_movie->frame.height};
        library.textures.push_back(camera_high_movie->frame);
        std::cout<<"WELCOME_CAMERA_MOVIES cameraLow="<<camera_low_movie->frame_count()<<" frames/"<<camera_low_movie->duration()<<"s cameraHigh="<<camera_high_movie->frame_count()<<" frames/"<<camera_high_movie->duration()<<"s audio=muted\n";
    }
    std::vector<TeamLogo> team_logos;
    std::shared_ptr<assets::AptMovieContext> logo_context;
    std::shared_ptr<assets::AptMovieContext> first_team_context;
    std::unordered_map<std::uint64_t,assets::AptTextureBinding> logo_textures;
    if(preview.empty()||test_team_logo_direct||test_profile_name_direct){
        const auto* predefined=db.find_collection("challenge_team_logos","predefined");
        if(!predefined)throw std::runtime_error("Owned database is missing challenge_team_logos/predefined");
        constexpr std::uint64_t logo_id_field=0xC25F26D48CEABD7Cull;
        for(const auto& collection:db.collections()){
            if(collection.class_key!=predefined->class_key||collection.parent!=predefined->key)continue;
            const auto field=db.resolve_field(collection,logo_id_field);
            if(!field||!field->value||!field->value->is_text())throw std::runtime_error("Predefined team logo has no native asset ID: "+db.name(collection.key));
            const auto id_text=field->value->text();
            const auto id=std::stoull(id_text,nullptr,0);
            auto name=db.name(collection.key);
            if(!name.starts_with("logo_"))throw std::runtime_error("Predefined team logo has an unexpected name: "+name);
            name.erase(0,5);
            team_logos.push_back({std::move(name),id});
        }
        if(team_logos.size()!=42)throw std::runtime_error("Owned challenge_team_logos/predefined count changed; expected 42 native choices");
        assets::BigArchive characters(data/"content/createacharacter.big"); // the logo's own texture, by its id (as pause_menu_host.hpp)
        for(const auto& logo:team_logos){
            try{
                char file[80];std::snprintf(file,sizeof file,"data/content/createacharacter/texture/0x%016llx.rx2",static_cast<unsigned long long>(logo.asset_id));
                const auto binding=library.load_image_archive(characters,file);
                logo_textures.emplace(logo.asset_id,binding);
                std::cout<<"TEAM_LOGO_ASSET "<<logo.name<<" id="<<logo.asset_id<<" texture="<<binding.width<<'x'<<binding.height<<'\n';
            }catch(const std::exception& e){std::cout<<"TEAM_LOGO_TEXTURE_UNAVAILABLE "<<logo.name<<" id="<<logo.asset_id<<" reason="<<e.what()<<'\n';}
        }
        logo_context=library.load("source/screens/TeamSkater_Selection/team_management");
        first_team_context=library.load("source/screens/TeamSkater_Selection/team_management_boot");
    }
    Host host;host.edge_offset=edge;host.buttons=&library.buttons;
    host.team_logos=&team_logos;host.logo_textures=std::move(logo_textures);
    host.load_profile_data(profile_save);host.load_settings(settings_save);host.load_team_identity(team_save);
    if(test_reload_setup){
        const bool saved_logo_is_valid=std::any_of(team_logos.begin(),team_logos.end(),[&](const TeamLogo& logo){return logo.asset_id==host.team_logo_id;});
        if(!host.settings_loaded||host.settings_data.difficulty!=1||host.settings_data.camera_height!=0||
           host.profile_name!="Parity Skater"||!host.team_identity_loaded||host.team_name!="Parity Team"||!saved_logo_is_valid)
            throw std::runtime_error("Setup restart check did not restore the expected synthetic profile, team/logo, and Welcome settings");
        std::cout<<"STARTUP_RELOAD_VALIDATED profile=\""<<host.profile_name<<"\" team=\""<<host.team_name
                 <<"\" logo_id="<<host.team_logo_id<<" difficulty="<<host.settings_data.difficulty
                 <<" camera_height="<<host.settings_data.camera_height<<"; WelcomeFlow will be skipped\n";
    }
    std::unique_ptr<assets::AptPlayer> player,name_background_player;
    std::unique_ptr<assets::AptPlayer> movie_skip_player;
    if(movie_skip_context){
        movie_skip_player=std::make_unique<assets::AptPlayer>(movie_skip_context,&host);
        movie_skip_player->root().goto_label("intro",true);movie_skip_player->flush_actions();
    }
    assets::WelcomeSetupModel welcome_model;
    std::unique_ptr<assets::WelcomeSetupScreen> welcome_screen;
    bool welcome_host_producers_released=false;
    auto screen_call=[&](std::string_view method,std::span<const assets::AptValue> args={}){const auto screen=player->variable(player->root(),"screen");if(screen.is_undefined())throw std::runtime_error("Original screen class did not construct");player->call_method(screen,method,args);player->flush_actions();};
    bool movie_skip_visible=false,movie_skip_dismissed=false;
    auto set_movie_skip_visible=[&](bool visible){
        if(!movie_skip_player||movie_skip_visible==visible)return;
        const auto screen=movie_skip_player->variable(movie_skip_player->root(),"screen");
        if(screen.is_undefined())throw std::runtime_error("Original movie-skip prompt class did not construct");
        movie_skip_player->call_method(screen,visible?"ShowMovieSkip":"HideMovieSkip",{});
        movie_skip_player->flush_actions();movie_skip_visible=visible;
        std::cout<<"MOVIE_SKIP_PROMPT "<<(visible?"show":"hide")<<" source=original_fmv_popup\n";
    };
    auto set_state=[&](int value){const std::array<assets::AptValue,1> args{assets::AptValue::of(value)};screen_call("SetState",args);std::cout<<"SCREEN SetState("<<value<<")\n";};
    auto set_named_state=[&](const char* name){const std::array<assets::AptValue,1> args{assets::AptValue::of(name)};screen_call("SetState",args);std::cout<<"SCREEN SetState("<<name<<")\n";};
    auto fit_coach_frank_description=[&](){if(auto* description=player->root().find("mContainer.mContent.mDescription.bodyTitle")){description->set_auto_size("none");description->set_x(2.f);}};
    auto open=[&](std::shared_ptr<assets::AptMovieContext> asset,const char* name){host.intro_complete=host.outro_complete=false;player=std::make_unique<assets::AptPlayer>(asset,&host);player->root().goto_label("intro",true);player->flush_actions();std::cout<<"BOOT_STAGE "<<name<<'\n';};
    open(context,preview.empty()?"ESRB":preview.c_str());if(!preview.empty()){if(preview=="skate101"){screen_call("OnLoaded");std::cout<<"APT_LIFECYCLE screen.OnLoaded() diagnostic\n";}set_state(state);if(preview=="coachfrank"&&state==9)fit_coach_frank_description();}
    viewer::Win32Window window(L"Skate 3 - original boot sequence",1280,720,!hidden);render::VulkanRenderer::Options options;options.validation=validation; // upscale: the default bicubic
    render::VulkanRenderer renderer(window.native(),window.width(),window.height(),options);renderer.upload_ui_textures(library.textures);
    render::FrameParams params;params.show_collision=params.show_gizmos=params.show_map=params.show_skater=false;params.clear_colour={0,0,0};
    std::vector<render::UiVertex> vertices;std::vector<render::UiBatch> batches;
    auto append_camera_preview=[&](std::uint32_t slot,float x,float y,float width,float height){
        const float sx=render::frame_x_scale(renderer.render_extent()); // the APT stage's 16:9 frame (widescreen)
        const float x0=(x*(2.f/1280.f)-1.f)*sx,x1=((x+width)*(2.f/1280.f)-1.f)*sx;
        const float y0=y*(2.f/720.f)-1.f,y1=(y+height)*(2.f/720.f)-1.f;
        const std::array<std::array<float,4>,6> quad{{{x0,y0,0.f,0.f},{x1,y0,1.f,0.f},{x1,y1,1.f,1.f},{x0,y0,0.f,0.f},{x1,y1,1.f,1.f},{x0,y1,0.f,1.f}}};
        const auto first=static_cast<std::uint32_t>(vertices.size());
        for(const auto& q:quad){render::UiVertex v;v.position[0]=q[0];v.position[1]=q[1];v.uv[0]=q[2];v.uv[1]=q[3];std::fill(std::begin(v.colour),std::end(v.colour),1.f);v.texture=slot;vertices.push_back(v);}
        batches.push_back({first,6,false});
    };
    enum class Stage{legal,movie,press,accepted,career_movie,coach_frank,skate101,welcome,team_name,team_logos,first_team,profile_name,coach_intro_movie,editor_handoff,preview};Stage stage=preview.empty()?Stage::legal:Stage::preview;
    std::wstring team_name_input,profile_name_input;
    // ==== text entry ==== The name being typed: the editor every typed entry uses (assets::TextEdit: caret, selection, clipboard),
    // fed by the window's key queue (key repeat included). Any printable ASCII types; the name rules are checked on Enter as before.
    assets::TextEdit name_edit;
    auto begin_name_edit=[&](const std::wstring& initial){
        name_edit.max_length=16;name_edit.valid_characters.clear();
        for(char c=0x20;c<0x7f;++c)name_edit.valid_characters+=c;
        name_edit.set(utf8_from_wide(initial));window.set_text_keys(true);};
    auto name_edit_value=[&]{
        for(const auto& key:window.consume_text_keys())name_edit.apply(key,window.text_clipboard());
        return std::wstring(name_edit.text().begin(),name_edit.text().end());};
    double stage_ms=0,apt_ms=0,movie_skip_apt_ms=0,camera_preview_ms=0;bool camera_preview_started=false;int coach_frank_choice=-1,test_coach_input_phase=0,test_welcome_phase=0,test_first_team_phase=0,test_logo_navigation_phase=0;std::size_t test_logo_initial_selection=0;bool ready=false,start_down=false,admission_reported=false,handoff_movie_frame=false,press_outro_started=false,test_logo_input_sent=false,logo_nav_workaround_reported=false;WORD previous_pad_buttons=0;auto welcome_input_ready=std::chrono::steady_clock::time_point::min();auto coach_input_ready=std::chrono::steady_clock::time_point::min();auto logo_input_ready=std::chrono::steady_clock::time_point::min();auto first_team_input_ready=std::chrono::steady_clock::time_point::min();auto test_coach_input_ready=std::chrono::steady_clock::time_point::min();auto test_setup_input_ready=std::chrono::steady_clock::time_point::min();
    // Backend 22 -> audio mode 10 with +1204 set: the ambience zone override fades bed 23 in.
    auto press_start=[&](){set_movie_skip_visible(false);movie_skip_dismissed=false;stage=Stage::press;stage_ms=apt_ms=0;ready=false;start_down=false;open(press,"press-start");
        if(bed){std::cout<<"AMBIENCE press-start bed fade-in\n";if(!mute)bed->start();}};
    // 82609238: Start plays `titlescreen_start` (no repeat); 82495D54 then clears +1204, so the
    // zone override ends and the bed fades out over the zone's fade-out time.
    auto begin_career_movie=[&](){set_movie_skip_visible(false);movie_skip_dismissed=false;stage=Stage::career_movie;stage_ms=apt_ms=0;admission_reported=false;player.reset();career_movie->start();std::cout<<"BOOT_STAGE intro_movie (native FE state 0x18)\n";};
    auto begin_play_skate_route=[&](){name_background_player.reset();set_movie_skip_visible(false);movie_skip_dismissed=false;stage=Stage::coach_intro_movie;stage_ms=0;player.reset();coach_intro_movie->start();window.set_title(L"Skate 3 - Coach Frank Introduction");std::cout<<"BOOT_STAGE coach_frank_intro (native FE state 0x18; Play Skate 3 message 0x8F)\n";};
    auto begin_coach_frank=[&](){stage=Stage::coach_frank;stage_ms=apt_ms=0;ready=false;start_down=false;coach_frank_choice=-1;open(coach_context,"CoachFrank (native FE state 0x0A, authored state 9)");set_state(9);fit_coach_frank_description();};
    auto begin_welcome=[&](){
        stage=Stage::welcome;stage_ms=apt_ms=0;welcome_host_producers_released=false;
        welcome_model.difficulty=host.settings_data.difficulty;welcome_model.camera_height=host.settings_data.camera_height;welcome_model.welcome_complete=false;
        welcome_screen=std::make_unique<assets::WelcomeSetupScreen>(welcome_context,welcome_model);
        welcome_screen->textures=[&](std::string_view name)->const assets::AptTextureBinding*{
            std::string key(name);std::transform(key.begin(),key.end(),key.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
            if((key=="mimagelow"||key=="low"||key.find("cameralow")!=std::string::npos)&&camera_low_movie)return &camera_low_texture;
            if((key=="mimagehigh"||key=="high"||key.find("camerahigh")!=std::string::npos)&&camera_high_movie)return &camera_high_texture;
            const auto it=library.buttons.find(std::string(name));return it==library.buttons.end()?nullptr:&it->second;
        };
        welcome_screen->open();window.set_title(L"Skate 3 - Welcome Setup");
        std::cout<<"BOOT_STAGE WelcomeFlow (authored bootflow/welcomescreen; difficulty and camera)\n";
    };
    auto restart_camera_previews=[&](){
        camera_low_movie=std::make_unique<viewer::StartupMovie>(data/"movies"/"cameraLow_english_ntsc.vp6",true,0.f);
        camera_high_movie=std::make_unique<viewer::StartupMovie>(data/"movies"/"cameraHigh_english_ntsc.vp6",true,0.f);
        camera_preview_ms=0;
        renderer.update_ui_texture(camera_low_slot,camera_low_movie->frame);
        renderer.update_ui_texture(camera_high_slot,camera_high_movie->frame);
        std::cout<<"WELCOME_CAMERA_PREVIEWS_LOOPED\n";
    };
    assets::AptPlayer* name_entry_owner=nullptr;
    std::string last_name_entry_title,last_name_entry_body;
    auto set_name_entry_text=[&](bool profile,std::wstring_view value){
        if(!player)return;
        const auto typed=utf8_from_wide(value);
        if(!profile)host.team_name=typed;
        const std::string title=profile?"Enter Profile Name":"Enter New Team Name";
        const std::string body=typed==name_edit.text()?name_edit.display():typed.empty()?"|":typed; // the caret / selection marked
        if(name_entry_owner!=player.get()||title!=last_name_entry_title||body!=last_name_entry_body){
            const std::array<assets::AptValue,2> info{assets::AptValue::of(title),assets::AptValue::of(body)};
            screen_call("SetInfo",info);
            if(auto* panel=player->root().child("mcPanel"))panel->set_visible(true);
            if(auto* picker=player->root().find("mcPanel.mMenuPicker"))picker->set_visible(true);
            if(auto* list=player->root().find("mcPanel.mMenuPicker.mMenuPicker"))list->set_visible(true);
        auto set_popup_line=[&](unsigned index,std::string_view text,float y,std::uint32_t color){
                const auto prefix="mcPanel.mMenuPicker.mMenuPicker.dummy"+std::to_string(index);
                auto* row=player->root().find(prefix);
                if(row){row->set_visible(true);row->set_y(y);}
                const auto stage_width=player->root().movie().asset?static_cast<float>(player->root().movie().asset->width):1280.f;
                auto centre_label=[&](assets::AptInstance& label){
                    label.set_text(text);label.set_auto_size("center");label.set_text_colour(color);
                    std::vector<const assets::AptInstance*> ancestors;
                    for(auto* parent=label.parent();parent&&parent!=&player->root();parent=parent->parent())ancestors.push_back(parent);
                    assets::AptMatrix parent_matrix{};
                    for(auto it=ancestors.rbegin();it!=ancestors.rend();++it){
                        const auto& child=(*it)->matrix();const auto p=parent_matrix;
                        parent_matrix={p.a*child.a+p.c*child.b,p.b*child.a+p.d*child.b,p.a*child.c+p.c*child.d,p.b*child.c+p.d*child.d,p.a*child.tx+p.c*child.ty+p.tx,p.b*child.tx+p.d*child.ty+p.ty};
                    }
                    if(std::abs(parent_matrix.a)>1e-6f){
                        const float target_x=stage_width*.5f;
                        label.set_x((target_x-parent_matrix.c*label.y()-parent_matrix.tx)/parent_matrix.a-label.width()*.5f);
                    }
                };
                for(const auto* suffix:{".mText.mOuterGlow.mFlicker.TEXTLABEL",".mText.mTitle.TEXTLABEL",".mText.mInnerGlow.mFlicker.TEXTLABEL"})
                    if(auto* label=player->root().find(prefix+suffix)){label->set_visible(true);centre_label(*label);}
            };
            set_popup_line(1,title,275.f,0x8fd9ffu);
            set_popup_line(0,body,325.f,0xffffffffu);
            name_entry_owner=player.get();last_name_entry_title=title;last_name_entry_body=body;
        }
    };
    auto begin_team_name=[&](){stage=Stage::team_name;stage_ms=0;team_name_input.assign(host.team_name.begin(),host.team_name.end());begin_name_edit(team_name_input);host.logo_confirmed=false;host.first_team_active=false;name_background_player=std::move(player);open(name_entry_context,"Team-name entry (original framed sk8popup APT, keyboard adapter active)");player->root().set_visible(true);screen_call("OnLoaded");const std::array<assets::AptValue,1> popup_state{assets::AptValue::of(1)};screen_call("SetState",popup_state);screen_call("Popup");name_entry_owner=nullptr;set_name_entry_text(false,team_name_input);window.set_title(L"Skate 3 - Enter New Team Name");std::cout<<"BOOT_STAGE team-name PC keyboard capture in the original framed popup APT (native FE state 0x2E; limit 16 ASCII characters)\n";};
    auto begin_skate101=[&](){stage=Stage::skate101;stage_ms=apt_ms=0;host.challenge101_fe_popped=false;open(tutorial_context,"Skate 101 (native authored screen state 36)");screen_call("OnLoaded");set_state(36);window.set_title(L"Skate 3 - Coach Frank's Skate School");std::cout<<"BOOT_STAGE skate101_intro (Coach Frank Yes choice)\n";};
    auto continue_skate101=[&](){const std::array<assets::AptValue,2> args{assets::AptValue::of(2),assets::AptValue::of(0)};screen_call("UpdateInput",args);std::cout<<"SKATE101_INPUT Continue\n";set_state(2);host.challenge101_fe_popped=true;std::cout<<"FE_ONMENUSELECT state=0x0A selected=2 handler=8260A218\nFE_POPSTATE state=0x0A\n";host.outro_complete=false;if(!player->root().frame_of_label("outro"))throw std::runtime_error("Skate 101 APT has no authored outro label");player->root().goto_label("outro",true);player->flush_actions();std::cout<<"BOOT_SKATE101_OUTRO_TIMELINE\n";};
    auto begin_team_logos=[&](){window.set_text_keys(false);name_background_player.reset();host.team_name=utf8_from_wide(team_name_input);if(!test_team_logo_direct)host.save_team_identity(host.team_name,host.team_identity_loaded?host.team_logo_id:0);host.first_team_active=false;host.selected_logo=0;if(host.team_identity_loaded){const auto saved=std::find_if(team_logos.begin(),team_logos.end(),[&](const TeamLogo& logo){return logo.asset_id==host.team_logo_id;});if(saved!=team_logos.end())host.selected_logo=static_cast<std::size_t>(saved-team_logos.begin());}test_logo_initial_selection=host.selected_logo;test_logo_navigation_phase=0;host.logo_confirmed=host.logo_reported=false;test_logo_input_sent=false;stage=Stage::team_logos;stage_ms=apt_ms=0;open(logo_context,"TeamManagement (native FE state 0x3F)");set_named_state("State_NewCareerLogos");screen_call("ShowTeamLogos");screen_call("UpdateTeamInfo");window.set_title(L"Skate 3 - Choose Team Logo");};
    auto begin_first_team=[&](){name_background_player.reset();stage=Stage::first_team;stage_ms=apt_ms=0;host.logo_confirmed=false;host.first_team_action=-1;host.profile_name_requested=false;host.first_team_active=true;open(first_team_context,"FirstTeamMember (native FE state 0x43, authored state 112)");set_named_state("State_FirstTeamMember");};
    auto begin_profile_name=[&](){stage=Stage::profile_name;stage_ms=0;profile_name_input.assign(host.profile_name.begin(),host.profile_name.end());begin_name_edit(profile_name_input);host.profile_name_requested=false;host.first_team_active=false;name_background_player=std::move(player);open(name_entry_context,"Profile-name entry (original framed sk8popup APT)");player->root().set_visible(true);screen_call("OnLoaded");const std::array<assets::AptValue,1> popup_state{assets::AptValue::of(1)};screen_call("SetState",popup_state);screen_call("Popup");name_entry_owner=nullptr;set_name_entry_text(true,profile_name_input);window.set_title(L"Skate 3 - Enter Profile Name");std::cout<<"BOOT_STAGE profile-name PC keyboard capture in the original framed popup APT (native FE state 0x2E; maximum 16 characters)\n";};
    auto show_editor_handoff=[&](viewer::StartupEditorRoute route,const char* native_branch){
        const char* route_name=route==viewer::StartupEditorRoute::customize?"Customize":route==viewer::StartupEditorRoute::presets?"Presets":"Play Skate 3";
        name_background_player.reset();stage=Stage::editor_handoff;stage_ms=0;handoff_movie_frame=false;
        host.editor_handoff=viewer::StartupEditorHandoff{route,host.profile_name,host.team_name,host.team_logo_id,host.settings_data.difficulty,host.settings_data.camera_height};
        if(route==viewer::StartupEditorRoute::play_skate_3){
            const auto root=std::filesystem::current_path();
            const auto executable=root/"build-vulkan-debug"/"tools"/"deck_viewer"/"Release"/"skate3_deck_viewer_careerhost.exe";
            // ==== dev setup ==== "retail": the board profile the game builds from your db.big (tools/retail_cache)
            const auto board_file=root/"private"/"board-v4.s3deck";
            const std::filesystem::path board=std::filesystem::is_regular_file(board_file)?board_file:std::filesystem::path("retail");
            const auto map=root/"private"/"University.skate";
            if(!std::filesystem::is_regular_file(executable)||!viewer::map_available(map))
                throw std::runtime_error("Play Skate 3 playtest launch needs the built Deck/Skater viewer and University's world stream (or private/University.skate)");
            std::wstring command=L"\""+executable.native()+L"\" \""+board.native()+L"\" \""+map.native()+L"\" --physical-skater --no-vsync --career-progress-save \""+career_save.native()+L"\"";
            command+=L" --embed-parent-window "+std::to_wstring(reinterpret_cast<std::uintptr_t>(window.native().hwnd));
            if(hidden)command+=L" --hidden --frames 2";
            STARTUPINFOW startup_info{sizeof(startup_info)};PROCESS_INFORMATION process_info{};
            const DWORD creation_flags=hidden?CREATE_NO_WINDOW:0;
            if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,creation_flags,nullptr,root.c_str(),&startup_info,&process_info))
                throw std::runtime_error("Could not launch the Deck/Skater playtest (Win32 error "+std::to_string(GetLastError())+")");
            CloseHandle(process_info.hThread);
            if(hidden){
                const auto wait_result=WaitForSingleObject(process_info.hProcess,180000);
                if(wait_result!=WAIT_OBJECT_0){
                    TerminateProcess(process_info.hProcess,124);
                    WaitForSingleObject(process_info.hProcess,5000);
                    CloseHandle(process_info.hProcess);
                    throw std::runtime_error("Headless Deck/Skater child did not finish within 180 seconds");
                }
                DWORD child_exit_code=1;
                if(!GetExitCodeProcess(process_info.hProcess,&child_exit_code)){
                    CloseHandle(process_info.hProcess);
                    throw std::runtime_error("Could not read the headless Deck/Skater child exit code");
                }
                std::cout<<"PLAYTEST_CHILD_EXIT code="<<child_exit_code<<'\n';
                if(child_exit_code!=0){
                    CloseHandle(process_info.hProcess);
                    throw std::runtime_error("Headless Deck/Skater child exited with code "+std::to_string(child_exit_code));
                }
            }
            CloseHandle(process_info.hProcess);
            std::cout<<"PLAYTEST_LAUNCHED target=DeckSkater pid="<<process_info.dwProcessId<<" native_branch="<<native_branch
                     <<" profile=\""<<host.editor_handoff->profile_name<<"\" team=\""<<host.editor_handoff->team_name
                     <<"\" logo_id="<<host.editor_handoff->team_logo_id<<" difficulty="<<host.editor_handoff->difficulty
                     <<" camera_height="<<host.editor_handoff->camera_height<<(hidden?" mode=headless-smoke\n":" mode=interactive\n");
            window.set_title(L"Skate 3 - Playtest");
            return;
        }
        const std::wstring label(route_name,route_name+std::char_traits<char>::length(route_name));window.set_title(L"Skate 3 - "+label+L" editor handoff");
        std::cout<<"EDITOR_HANDOFF_READY route="<<route_name<<" native_branch="<<native_branch
                 <<" profile=\""<<host.editor_handoff->profile_name<<"\" team=\""<<host.editor_handoff->team_name
                 <<"\" logo_id="<<host.editor_handoff->team_logo_id<<" difficulty="<<host.editor_handoff->difficulty
                 <<" camera_height="<<host.editor_handoff->camera_height<<"; friend-owned editor can be plugged in here\n";
    };
    auto accept=[&](){if(stage==Stage::press&&ready&&stage_ms>1500){play_record("titlescreen_start");if(bed){std::cout<<"AMBIENCE press-start bed fade-out\n";if(!mute)bed->fade_out();}
        set_state(2);stage=Stage::accepted;stage_ms=0;host.outro_complete=false;press_outro_started=false;std::cout<<"BOOT_START_ACCEPTED; finishing press-start outro before the native first-run intro\n";}};
    auto advance=[&](double dt){
        stage_ms+=dt;
        if(stage==Stage::legal&&stage_ms>=4000){stage=Stage::movie;stage_ms=apt_ms=0;player.reset();movie->start();std::cout<<"BOOT_STAGE EA/Black Box\n";}
        if(stage==Stage::movie||stage==Stage::career_movie||stage==Stage::coach_intro_movie){
            movie_skip_apt_ms+=dt;
            if(movie_skip_player){const auto step=movie_skip_player->milliseconds_per_frame();if(!step)throw std::runtime_error("Invalid original movie-skip APT frame duration");while(movie_skip_apt_ms>=step){movie_skip_player->advance();movie_skip_apt_ms-=step;}}
            auto& active=stage==Stage::movie?movie:(stage==Stage::career_movie?career_movie:coach_intro_movie);
            const auto slot=stage==Stage::movie?movie_slot:(stage==Stage::career_movie?career_movie_slot:coach_intro_movie_slot);
            const auto skip_after=stage==Stage::movie?interrupt_ms:(stage==Stage::career_movie?career_interrupt_ms:coach_intro_interrupt_ms);
            set_movie_skip_visible(stage_ms>=skip_after&&!movie_skip_dismissed);
            const auto time=active->position(stage_ms/1000.);if(active->advance(time))renderer.update_ui_texture(slot,active->frame);
            if(time>=active->duration()){set_movie_skip_visible(false);active->close();if(stage==Stage::movie)press_start();else if(stage==Stage::career_movie)begin_coach_frank();else show_editor_handoff(viewer::StartupEditorRoute::play_skate_3,"next_native_fe_state_0x0B");}return;
        }
        if(stage==Stage::welcome){
            welcome_screen->update(dt/1000.);
            const bool camera_choice=welcome_screen->state()==1||welcome_screen->state()==2;
            if(camera_choice&&camera_low_movie&&camera_high_movie){
                if(!camera_preview_started){camera_low_movie->start();camera_high_movie->start();camera_preview_started=true;camera_preview_ms=0;std::cout<<"WELCOME_CAMERA_PREVIEWS_STARTED audio=muted\n";}
                camera_preview_ms+=dt/1000.;
                if(camera_preview_ms>=std::min(camera_low_movie->duration(),camera_high_movie->duration()))restart_camera_previews();
                else {
                    const auto low_time=camera_low_movie->position(camera_preview_ms),high_time=camera_high_movie->position(camera_preview_ms);
                    if(camera_low_movie->advance(low_time))renderer.update_ui_texture(camera_low_slot,camera_low_movie->frame);
                    if(camera_high_movie->advance(high_time))renderer.update_ui_texture(camera_high_slot,camera_high_movie->frame);
                }
            }else camera_preview_started=false;
            if(welcome_screen->state()==3&&!welcome_host_producers_released){
                // The startup host releases its preview lifecycle after the original camera clips have played.
                welcome_screen->preview_released(0);welcome_screen->preview_released(1);welcome_host_producers_released=true;
                host.save_welcome_settings(welcome_model.difficulty,welcome_model.camera_height);
                std::cout<<"WELCOME_PREVIEW_HOST_COMPLETE producer0=cameraLow producer1=cameraHigh\n";
                if(welcome_model.welcome_complete)begin_career_movie();
            }
            return;
        }
        if(stage==Stage::editor_handoff)return;
        apt_ms+=dt;const auto step=player->milliseconds_per_frame();if(!step)throw std::runtime_error("Invalid original APT frame duration");
        while(apt_ms>=step){player->advance();apt_ms-=step;}
        // SetState(2) plays the child spotlight fadeout. Retail then asks the root
        // screen to play its authored outro; this viewer must schedule that phase.
        if(stage==Stage::accepted&&!press_outro_started&&stage_ms>=1400){
            press_outro_started=true;
            if(!player->root().frame_of_label("outro"))throw std::runtime_error("Press-start APT has no authored outro label");
            player->root().goto_label("outro",true);player->flush_actions();
            std::cout<<"BOOT_PRESS_OUTRO_TIMELINE\n";
        }
        // 82608FB0 also requests `titlescreen_startfx` (repeat); it has no sk8_menu/HOM/moment
        // sound, so 825DFAF0 sends nothing: logged as silent, as retail.
        if(stage==Stage::press&&host.intro_complete&&!ready){host.intro_complete=false;play_record("titlescreen_startfx");set_state(1);ready=true;std::cout<<"BOOT_PRESS_INTRO_COMPLETE\n";}
        if(stage==Stage::press&&test_start_ms>=0&&stage_ms>=test_start_ms){start_down=true;accept();test_start_ms=-1;start_down=false;}
        // StateBootFlow handler 82704BA8 waits for FE state 9 to leave before
        // entering Splash2State (82704C30); FE state 9 owns the native difficulty
        // and camera handlers 82609D38/82609BA0. Show Welcome before intro_movie.
        // Splash2State then plays intro_movie and the boot path continues through
        // FE state 0x0A / CoachFrank and the new-team keyboard.
        if(stage==Stage::accepted&&host.outro_complete){if(host.settings_loaded){if(test_reload_setup)std::cout<<"STARTUP_RELOAD WelcomeFlow skipped because Settings v13 was restored\n";begin_career_movie();}else begin_welcome();}
        if(stage==Stage::coach_frank&&host.outro_complete&&!admission_reported){admission_reported=true;if(coach_frank_choice==0){std::cout<<"BOOT_COACH_FRANK_COMPLETE; entering Skate 101 tutorial intro\n";begin_skate101();}else{std::cout<<"BOOT_COACH_FRANK_COMPLETE; entering team-name setup (No)\n";begin_team_name();}}
        if(stage==Stage::skate101&&host.outro_complete){
            if(!host.challenge101_fe_popped)throw std::runtime_error("Skate 101 OutroComplete arrived without the native Challenge101 FE PopState event");
            // Retail StateBootFlow::Challenge101 (82704D30) waits until FE 0x0A
            // is absent, then transitions to the team-name keyboard setup (82704DD8).
            std::cout<<"STATEBOOTFLOW state=0x0A absent; transition=team-name handler=82704D30->82704DD8\n";
            begin_team_name();
        }
    };
    if(test_coach_intro_movie){set_movie_skip_visible(false);stage=Stage::coach_intro_movie;stage_ms=apt_ms=0;player.reset();coach_intro_movie->start();window.set_title(L"Skate 3 - Coach Frank Introduction");std::cout<<"BOOT_STAGE coach_frank_intro diagnostic\n";}
    for(unsigned i=0;i<ticks;++i)advance(16);
    auto last=std::chrono::steady_clock::now();unsigned presented=0;bool previous=false;const auto run_begin=last;
    std::cout<<"Controls: Enter / controller Start; cutscenes show the original A Skip / B Cancel prompt when skippable (Enter skips, Backspace cancels); Welcome uses arrows/D-pad and Enter/A; type team and profile names with the PC keyboard, use Backspace to edit, and Enter to accept; logo picker uses arrows, WASD, D-pad or left stick and Enter/A. Escape closes. Original APT, fonts, button art, logos and VP6.\n";
    if(test_team_logo_direct){begin_team_name();team_name_input=L"Test Team";begin_name_edit(team_name_input);set_name_entry_text(false,team_name_input);}
    else if(test_profile_name_direct){begin_profile_name();profile_name_input=L"Test Skater";begin_name_edit(profile_name_input);set_name_entry_text(true,profile_name_input);}
    while(window.pump()){ // no Esc-to-quit: the window close button / Alt+F4 quit
        if(window.consume_resized())renderer.resize(window.width(),window.height());
        if(window.minimized()){Sleep(16);last=std::chrono::steady_clock::now();continue;}
        XINPUT_STATE pad{};XInputGetState(0,&pad);const WORD pad_pressed=static_cast<WORD>(pad.Gamepad.wButtons&~previous_pad_buttons);const bool down=(pad.Gamepad.wButtons&XINPUT_GAMEPAD_START)!=0;
        const bool can_skip_movie=(stage==Stage::movie&&stage_ms>=interrupt_ms)||(stage==Stage::career_movie&&stage_ms>=career_interrupt_ms)||(stage==Stage::coach_intro_movie&&stage_ms>=coach_intro_interrupt_ms);
        bool test_movie_skip=false;if(test_skip_all_movies&&can_skip_movie){test_movie_skip=true;std::cout<<"MOVIE_SKIP_TEST_INPUT A (all-movies diagnostic)\n";}else if(test_movie_skip_ms>=0&&can_skip_movie&&stage_ms>=test_movie_skip_ms){test_movie_skip=true;test_movie_skip_ms=-1;std::cout<<"MOVIE_SKIP_TEST_INPUT A\n";}
        const bool movie_skip_pressed=(pad_pressed&(XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_START))||test_movie_skip;
        const bool movie_skip_cancel_pressed=(pad_pressed&XINPUT_GAMEPAD_B);
        if(stage==Stage::press){if(down&&!previous)start_down=true;if(!down&&previous&&start_down){accept();start_down=false;}}
        else if(stage==Stage::movie&&movie_skip_pressed&&stage_ms>=interrupt_ms){set_movie_skip_visible(false);movie->close();press_start();std::cout<<"MOVIE_SKIPPED record=ea_intro input=A/Enter/Start\n";}
        else if(stage==Stage::career_movie&&movie_skip_pressed&&stage_ms>=career_interrupt_ms){set_movie_skip_visible(false);career_movie->close();begin_coach_frank();std::cout<<"MOVIE_SKIPPED record=intro_movie input=A/Enter/Start\n";}
        else if(stage==Stage::coach_intro_movie&&movie_skip_pressed&&stage_ms>=coach_intro_interrupt_ms){set_movie_skip_visible(false);coach_intro_movie->close();show_editor_handoff(viewer::StartupEditorRoute::play_skate_3,"next_native_fe_state_0x0B_after_FE_0x18");std::cout<<"MOVIE_SKIPPED record=coach_frank_intro input=A/Enter/Start\n";}
        else if(movie_skip_cancel_pressed&&movie_skip_visible&&(stage==Stage::movie||stage==Stage::career_movie||stage==Stage::coach_intro_movie)){movie_skip_dismissed=true;set_movie_skip_visible(false);std::cout<<"MOVIE_SKIP_PROMPT_CANCELLED input=B/Backspace\n";}
        else if(stage==Stage::coach_frank&&!host.outro_complete){
            int keycode=-1;
            const auto input_time=std::chrono::steady_clock::now();
            if(test_coach_yes){keycode=2;test_coach_yes=false;std::cout<<"COACH_TEST_INPUT SelectDefaultYes\n";}
            else if(test_coach_input&&test_coach_input_ready<=input_time){keycode=test_coach_input_phase==0?13:2;std::cout<<"COACH_TEST_INPUT "<<(keycode==13?"Down":"Select")<<"\n";test_coach_input_ready=input_time+std::chrono::milliseconds(120);if(++test_coach_input_phase==2)test_coach_input=false;}
            else if((pad_pressed&XINPUT_GAMEPAD_DPAD_UP))keycode=12;
            else if((pad_pressed&XINPUT_GAMEPAD_DPAD_DOWN))keycode=13;
            else if((pad_pressed&XINPUT_GAMEPAD_A))keycode=2;
            if(keycode>=0&&input_time>=coach_input_ready){const std::array<assets::AptValue,2> args{assets::AptValue::of(keycode),assets::AptValue::of(0)};screen_call("UpdateInput",args);coach_input_ready=input_time+std::chrono::milliseconds(120);if(keycode==2){if(auto* menu=player->root().find("mContainer.mContent.mMenuPicker")){const auto selected=player->call_method(assets::AptValue::of(menu),"GetValue",{}).to_number();if(std::isfinite(selected)&&selected>=0&&selected<=1&&selected==std::floor(selected))coach_frank_choice=static_cast<int>(selected);}std::cout<<"COACH_FRANK_SELECTED choice="<<coach_frank_choice<<" (0=Yes, 1=No)\n";set_state(2);if(!player->root().frame_of_label("outro"))throw std::runtime_error("Coach Frank APT has no authored outro label");player->root().goto_label("outro",true);player->flush_actions();std::cout<<"BOOT_COACH_FRANK_OUTRO_TIMELINE\n";}}
        }
        else if(stage==Stage::skate101&&!host.outro_complete){
            const bool test_select=test_skate101_continue&&host.intro_complete;
            const bool select=test_select||((pad_pressed&XINPUT_GAMEPAD_A)!=0);
            if(select&&host.intro_complete){if(test_select){test_skate101_continue=false;std::cout<<"SKATE101_TEST_INPUT Continue\n";}continue_skate101();}
        }
        else if(stage==Stage::welcome&&welcome_screen){
            std::optional<assets::FeInput> welcome_action;
            const auto input_time=std::chrono::steady_clock::now();
            if(test_setup_to_editor&&welcome_screen->ready()&&input_time>=welcome_input_ready&&test_welcome_phase<(test_welcome_camera_preview?3:4))
                welcome_action=test_welcome_phase==0?assets::FeInput::down:test_welcome_phase==1?assets::FeInput::up:assets::FeInput::select;
            else if((pad_pressed&XINPUT_GAMEPAD_DPAD_UP))welcome_action=assets::FeInput::up;
            else if((pad_pressed&XINPUT_GAMEPAD_DPAD_DOWN))welcome_action=assets::FeInput::down;
            else if((pad_pressed&XINPUT_GAMEPAD_DPAD_LEFT))welcome_action=assets::FeInput::left;
            else if((pad_pressed&XINPUT_GAMEPAD_DPAD_RIGHT))welcome_action=assets::FeInput::right;
            else if((pad_pressed&XINPUT_GAMEPAD_A))welcome_action=assets::FeInput::select;
            if(welcome_action){
                if(input_time>=welcome_input_ready){
                    welcome_screen->input(*welcome_action);
                    if(test_setup_to_editor&&test_welcome_phase<4){
                        auto* menu=welcome_screen->player()->root().find("mContainer.mContent.mMenu");
                        if(!menu)throw std::runtime_error("Headless Welcome navigation could not find the authored difficulty menu");
                        const double selected=welcome_screen->player()->call_method(assets::AptValue::of(menu),"GetValue",{}).to_number();
                        const int expected=test_welcome_phase==0?2:1;
                        if(!std::isfinite(selected)||selected!=expected)throw std::runtime_error("Headless Welcome navigation did not advance through the authored difficulty options");
                        if(test_welcome_phase==2&&welcome_model.difficulty!=1)throw std::runtime_error("Headless Welcome confirmation did not commit the selected difficulty");
                        if(test_welcome_phase==3&&(welcome_screen->state()!=3||welcome_model.camera_height!=0))throw std::runtime_error("Headless Welcome confirmation did not accept the low camera option");
                        const char* action=test_welcome_phase==0?"Down":test_welcome_phase==1?"Up":test_welcome_phase==2?"SelectDifficulty":"SelectCamera";
                        std::cout<<"STARTUP_TEST welcome input="<<action<<" selected="<<selected<<" throttle_ms=180\n";
                        ++test_welcome_phase;
                    }
                    welcome_input_ready=input_time+std::chrono::milliseconds(180);
                }
            }
        }
        else if(stage==Stage::team_name){
            if(test_setup_to_editor){team_name_input=L"Parity Team";std::cout<<"STARTUP_TEST team-name input=\"Parity Team\"\n";begin_team_logos();}
            else team_name_input=name_edit_value();
            set_name_entry_text(false,team_name_input);
            const bool valid_name=startup_name_valid(team_name_input);
            window.set_title(L"Skate 3 - Enter New Team Name");
            if(!test_setup_to_editor&&window.key_pressed(VK_RETURN)&&valid_name)begin_team_logos();
        }
        else if(stage==Stage::profile_name){
            if(test_setup_to_editor)profile_name_input=L"Parity Skater";
            else profile_name_input=name_edit_value();
            set_name_entry_text(true,profile_name_input);
            const bool valid_name=startup_profile_name_valid(profile_name_input);
            std::wstring title=L"Skate 3 - Enter Profile Name: "+profile_name_input+(valid_name?L"  (Enter accepts)":L"  (use letters, numbers and spaces)");window.set_title(title);
            if((window.key_pressed(VK_RETURN)||test_setup_to_editor)&&valid_name){
                if(test_setup_to_editor){std::cout<<"STARTUP_TEST profile-name input=\"Parity Skater\"\n";test_setup_to_editor=false;}
                window.set_text_keys(false);
                host.save_profile_name(utf8_from_wide(profile_name_input));
                const char* action=host.first_team_action==0?"Customize":host.first_team_action==1?"Presets":"Play Skate 3";
                const char* native_route=host.first_team_action==0?"message_0x8E":host.first_team_action==1?"push_FE_0x44":"message_0x8F";
                std::cout<<"PROFILE_NAME_SAVED name="<<host.profile_name<<" first_team_action="<<host.first_team_action<<" action="<<action<<" native_branch="<<native_route<<"\n";
                if(host.first_team_action==2)begin_play_skate_route();
                else show_editor_handoff(host.first_team_action==0?viewer::StartupEditorRoute::customize:viewer::StartupEditorRoute::presets,native_route);
            }
        }
        else if(stage==Stage::team_logos){
            auto logo_cursor=[&]()->std::optional<std::pair<double,double>>{
                const auto screen=player->variable(player->root(),"screen");if(!screen.object)return {};
                const auto row=screen.object->props.find("mCurrentRowSelection"),column=screen.object->props.find("mCurrentColumnSelection");
                if(row==screen.object->props.end()||column==screen.object->props.end())return {};
                return std::pair{row->second.to_number(),column->second.to_number()};
            };
            auto send_logo_input=[&](int keycode){
                const auto before=logo_cursor();
                const std::array<assets::AptValue,2> args{assets::AptValue::of(keycode),assets::AptValue::of(0)};screen_call("UpdateInput",args);
                const auto after=logo_cursor();
                if(before&&after&&*before==*after){
                    const char* method=keycode==15?"NextColumn":keycode==14?"PrevColumn":keycode==13?"NextRow":"PrevRow";
                    const auto screen=player->variable(player->root(),"screen");player->call_method(screen,method,{});player->flush_actions();
                    if(!logo_nav_workaround_reported){std::cout<<"TEAM_LOGO_NAV_COMPONENT_FALLBACK method="<<method<<" (UpdateInput emitted nav sound but left its cursor unchanged)\n";logo_nav_workaround_reported=true;}
                }
            };
            const auto input_time=std::chrono::steady_clock::now();int navigation=-1;
            if((pad.Gamepad.wButtons&XINPUT_GAMEPAD_DPAD_LEFT))navigation=14;
            else if((pad.Gamepad.wButtons&XINPUT_GAMEPAD_DPAD_RIGHT))navigation=15;
            else if((pad.Gamepad.wButtons&XINPUT_GAMEPAD_DPAD_UP))navigation=12;
            else if((pad.Gamepad.wButtons&XINPUT_GAMEPAD_DPAD_DOWN))navigation=13;
            else {
                const int thumb_x=pad.Gamepad.sThumbLX,thumb_y=pad.Gamepad.sThumbLY;
                if(std::max(std::abs(thumb_x),std::abs(thumb_y))>XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE){
                    if(std::abs(thumb_x)>std::abs(thumb_y))navigation=thumb_x<0?14:15;
                    else navigation=thumb_y<0?13:12;
                }
            }
            if(test_team_logo_preview&&test_logo_navigation_phase<5&&stage_ms>=500.+180.*test_logo_navigation_phase){
                static constexpr int test_logo_directions[]{15,13,14,12,15};
                const auto before=logo_cursor();const auto keycode=test_logo_directions[test_logo_navigation_phase];
                send_logo_input(keycode);
                const auto after=logo_cursor();
                if(!before||!after||*before==*after)throw std::runtime_error("Headless team-logo navigation did not move the authored row/column cursor");
                std::cout<<"STARTUP_TEST logo-navigation direction="<<(keycode==15?"Right":keycode==14?"Left":keycode==13?"Down":"Up")
                         <<" row="<<after->first<<" column="<<after->second<<"\n";
                ++test_logo_navigation_phase;logo_input_ready=input_time+std::chrono::milliseconds(180);
            }
            if(navigation>=0&&input_time>=logo_input_ready){send_logo_input(navigation);logo_input_ready=input_time+std::chrono::milliseconds(180);}
            const bool test_select=test_setup_to_editor&&(!test_team_logo_preview||test_logo_navigation_phase>=5)&&stage_ms>=500&&!test_logo_input_sent;
            const bool select=test_select||(pad_pressed&XINPUT_GAMEPAD_A)!=0;
            if(select&&!host.logo_confirmed&&input_time>=logo_input_ready){
                if(test_select){test_logo_input_sent=true;std::cout<<"STARTUP_TEST logo-select AptNext\n";}
                send_logo_input(2);
                if(!host.logo_confirmed){
                    const auto screen=player->variable(player->root(),"screen");
                    if(!screen.object)throw std::runtime_error("Team-logo selection has no authored screen object");
                    const auto row=screen.object->props.find("mCurrentRowSelection"),column=screen.object->props.find("mCurrentColumnSelection");
                    if(row==screen.object->props.end()||column==screen.object->props.end())throw std::runtime_error("Team-logo selection is missing the authored row/column cursor");
                    const std::array<assets::AptValue,2> cursor{row->second,column->second};
                    auto selected=player->call_method(screen,"CalculateTeamLogoIndexFromRowAndColumn",cursor).to_number();
                    if(!std::isfinite(selected)||selected<0||selected>=team_logos.size()||selected!=std::floor(selected))selected=row->second.to_number()*3.+column->second.to_number();
                    if(selected<0||selected>=team_logos.size()||selected!=std::floor(selected))throw std::runtime_error("Authored team-logo cursor resolved outside the available emblem list");
                    const std::array<assets::AptValue,2> args{assets::AptValue::of(selected),assets::AptValue::of(false)};
                    host.invoke(assets::AptValue::path("_global.TeamManagement"),"SelectLogo",args);
                    std::cout<<"TEAM_LOGO_SELECTION_FALLBACK authored_index="<<selected<<"\n";
                }
                if(!host.logo_confirmed)throw std::runtime_error("Team-logo selection did not confirm the current cursor");
                logo_input_ready=input_time+std::chrono::milliseconds(180);
            }
            if(host.logo_confirmed&&!host.logo_reported&&host.selected_logo<team_logos.size()){
                if(test_team_logo_preview){
                    if(test_logo_navigation_phase<5||host.selected_logo==test_logo_initial_selection)throw std::runtime_error("Headless team-logo navigation did not confirm a moved emblem");
                    std::cout<<"STARTUP_TEST logo-navigation-selected index="<<host.selected_logo<<" PASS\n";
                }
                host.logo_reported=true;host.save_team_identity(host.team_name,team_logos[host.selected_logo].asset_id);std::cout<<"TEAM_LOGO_SELECTED "<<team_logos[host.selected_logo].name<<" id="<<team_logos[host.selected_logo].asset_id<<" team="<<host.team_name<<'\n';begin_first_team();
            }
        }
        else if(stage==Stage::first_team){
            auto send_first_team_input=[&](int keycode){const std::array<assets::AptValue,2> args{assets::AptValue::of(keycode),assets::AptValue::of(0)};screen_call("UpdateInput",args);};
            const auto input_time=std::chrono::steady_clock::now();
            auto* menu=player->root().find("mTeamManagementBoot.mContent.mMenu");
            const double selected=menu?player->call_method(assets::AptValue::of(menu),"GetValue",{}).to_number():-1;
            if(test_setup_to_editor&&host.intro_complete&&input_time>=test_setup_input_ready&&test_first_team_phase<5){
                const int keycode=(std::isfinite(selected)&&selected==2)?2:13;
                send_first_team_input(keycode);
                if(keycode==13)++test_first_team_phase;
                std::cout<<"STARTUP_TEST first-team input="<<(keycode==13?"Down":"Select")<<" selected_before="<<selected<<"\n";
                test_setup_input_ready=input_time+std::chrono::milliseconds(240);
            }else{
                int keycode=-1;
                if((pad.Gamepad.wButtons&XINPUT_GAMEPAD_DPAD_UP))keycode=12;
                else if((pad.Gamepad.wButtons&XINPUT_GAMEPAD_DPAD_DOWN))keycode=13;
                else if((pad_pressed&XINPUT_GAMEPAD_A))keycode=2;
                if(keycode>=0&&input_time>=first_team_input_ready){send_first_team_input(keycode);first_team_input_ready=input_time+std::chrono::milliseconds(120);}
            }
            if(host.profile_name_requested)begin_profile_name();
        }
        else if(stage==Stage::preview){if(test_skate101_continue&&preview=="skate101"&&host.intro_complete){test_skate101_continue=false;std::cout<<"SKATE101_TEST_INPUT Continue\n";continue_skate101();}if(test_coach_input&&preview=="coachfrank"&&test_coach_input_ready<=std::chrono::steady_clock::now()){const int code=test_coach_input_phase==0?13:2;const std::array<assets::AptValue,2> args{assets::AptValue::of(code),assets::AptValue::of(0)};screen_call("UpdateInput",args);std::cout<<"COACH_TEST_INPUT "<<(code==13?"Down":"Select")<<"\n";test_coach_input_ready=std::chrono::steady_clock::now()+std::chrono::milliseconds(120);if(++test_coach_input_phase==2){test_coach_input=false;if(auto* menu=player->root().find("mContainer.mContent.mMenuPicker")){const auto selected=player->call_method(assets::AptValue::of(menu),"GetValue",{}).to_number();if(std::isfinite(selected)&&selected>=0&&selected<=1&&selected==std::floor(selected))coach_frank_choice=static_cast<int>(selected);}std::cout<<"COACH_FRANK_SELECTED choice="<<coach_frank_choice<<" (0=Yes, 1=No)\n";set_state(2);if(!player->root().frame_of_label("outro"))throw std::runtime_error("Coach Frank APT has no authored outro label");player->root().goto_label("outro",true);player->flush_actions();std::cout<<"BOOT_COACH_FRANK_OUTRO_TIMELINE\n";std::cout<<"COACH_TEST_STATE frame="<<player->root().current_frame()<<"/"<<player->root().frame_count()<<" playing="<<player->root().playing()<<" intro="<<player->root().frame_of_label("intro").value_or(0)<<" outro="<<player->root().frame_of_label("outro").value_or(0)<<" callback="<<host.outro_complete<<"\n";}}if(down&&!previous)set_state(2);}
        previous=down;previous_pad_buttons=pad.Gamepad.wButtons;
        const auto now=std::chrono::steady_clock::now();const auto elapsed=std::chrono::duration<double,std::milli>(now-last).count();last=now;
        if(!freeze)advance(fixed?16.:elapsed);
        for(const auto& sound:host.sounds)play_fe(sound);host.sounds.clear();
        vertices.clear();batches.clear();
        assets::set_apt_screen(renderer.render_extent()); // widescreen: UI and the 16:9 movies keep their proportions
        if(stage==Stage::movie||stage==Stage::career_movie||stage==Stage::coach_intro_movie||(stage==Stage::editor_handoff&&handoff_movie_frame)){
            const std::array<std::array<float,4>,6> quad{{{-1,-1,0,0},{1,-1,1,0},{1,1,1,1},{-1,-1,0,0},{1,1,1,1},{-1,1,0,1}}};
            const auto frame=render::reference_frame(renderer.render_extent());
            const auto slot=stage==Stage::movie?movie_slot:(stage==Stage::career_movie?career_movie_slot:coach_intro_movie_slot);
            for(const auto& q:quad){render::UiVertex v;v.position[0]=q[0]*frame.x_scale;v.position[1]=q[1]*frame.y_scale;v.uv[0]=q[2];v.uv[1]=q[3];std::fill(std::begin(v.colour),std::end(v.colour),1.f);v.texture=slot;vertices.push_back(v);}batches.push_back({0,6,false});
            if(movie_skip_visible&&movie_skip_player)movie_skip_player->render(vertices,batches);
        }else if(stage==Stage::welcome&&welcome_screen){
            welcome_screen->render(vertices,batches);
            if((welcome_screen->state()==1||welcome_screen->state()==2)&&camera_low_movie&&camera_high_movie){
                // Original cameraLow/cameraHigh VP6s occupy the two native 16:9 APT viewports.
                // The authored cyan selection frame remains visible around the inset image.
                append_camera_preview(camera_low_slot,379.f,347.f,254.f,143.f);
                append_camera_preview(camera_high_slot,648.f,347.f,254.f,143.f);
            }
        }else if(player){
            if(name_background_player)name_background_player->render(vertices,batches);
            player->render(vertices,batches);
        }
        params.ui={vertices,batches};const bool capture=!screenshot.empty()&&presented+1==frames;render::Capture image;
        if(renderer.draw_frame(params,capture?&image:nullptr)){++presented;if(capture){render::write_png_rgba(screenshot,image.rgba,image.width,image.height);std::cout<<"SCREENSHOT "<<screenshot.string()<<" vertices="<<vertices.size()<<'\n';}}
        if((frames&&presented>=frames)||(limit_seconds>0&&std::chrono::duration<double>(now-run_begin).count()>=limit_seconds))break;
    }
    renderer.wait_idle();if(player)for(const auto& warning:player->warnings())std::cout<<"APT_WARNING "<<warning<<'\n';if(movie_skip_player)for(const auto& warning:movie_skip_player->warnings())std::cout<<"APT_WARNING "<<warning<<'\n';
    std::cout<<"SHUTDOWN clean presented="<<presented<<" validation_messages="<<renderer.validation_messages()<<'\n';return renderer.validation_messages()?5:0;
}catch(const std::exception& e){std::cerr<<"STARTUP_ERROR "<<e.what()<<'\n';return 1;}}
