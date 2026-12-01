// Retail foot-strike Splice layers, adapted from skate-audio player/footsteps.rs.
// GPL-3.0-only; license in docs/licenses/skate-audio-reference-GPL-3.0.txt.
#pragma once
#include "aems_flip_audio.hpp"
#include "startup_fe_sound.hpp"
#include "collision_audio_assets.hpp"
#include "aems_iir2.hpp"
#include "rwac/skate3_splice.hpp"
namespace skate3::viewer::audio {
struct PlayerFootstepEq {
    float gain{1.f},q{3.f},peak_gain{1.f},peak_freq{96000.f},low{96000.f},high{};
};
class PlayerFootstepPeak {
    bool filtering_{}; float b0_{},b1_{},b2_{},a1_{},a2_{},x1_{},x2_{},y1_{},y2_{};
public:
    void prepare(const PlayerFootstepEq& e) {
        filtering_=e.peak_gain!=1.f; if(!filtering_)return;
        float w=std::clamp((e.peak_freq/48000.f)*6.2831853071795864769f,0.003141593f,3.1384511f);
        const float q=std::clamp(e.q,0.2f,20.f),a=std::sqrt(std::max(e.peak_gain,0.f));
        const float s=static_cast<float>(std::sin(double(w))),c=static_cast<float>(std::cos(double(w)));
        const float alpha=s/(2.f*q),a0=1.f+alpha/a,inv=1.f/a0;
        b0_=(1.f+alpha*a)*inv;b1_=(-2.f*c)*inv;b2_=(1.f-alpha*a)*inv;
        a1_=(-2.f*c)*inv;a2_=(1.f-alpha/a)*inv;
    }
    float process(float x,std::size_t i) {
        if(!filtering_)return x;
        float t;
        if((i&7u)==0)t=std::fma(b1_,x1_,std::fma(b2_,x2_,b0_*x+1.e-18f));
        else if((i&7u)==1)t=std::fma(b2_,x2_,std::fma(b1_,x1_,b0_*x+1.e-18f));
        else t=std::fma(b0_,x,std::fma(b2_,x2_,b1_*x1_+1.e-18f));
        const float y=std::fma(-a2_,y2_,std::fma(-a1_,y1_,t));
        x2_=x1_;x1_=x;y2_=y1_;y1_=y;return y;
    }
};
class PlayerFootstepSplice {
    struct Material { bool enabled{}; std::int32_t kind{-1},gain{},landing_gain{}; std::array<std::int32_t,3> ids{}; };
    struct Slot {
        std::vector<float> pcm; double cursor{};
        PlayerFootstepEq eq;
        std::array<skate3::viewer::AemsIir2,2> hp{skate3::viewer::AemsIir2(true),skate3::viewer::AemsIir2(true)},lp{skate3::viewer::AemsIir2(false),skate3::viewer::AemsIir2(false)};
        std::array<PlayerFootstepPeak,2> peak{};
        float env{}; // the FootStep SubMix env Sen0 level latched at this start (sub_82494550)
    };
    // FootStep SubMix (sub_82494188): Sub0 -> HI20 -> LI20 -> PI20 -> Sen0 (env bus) -> Pn21 -> Sen0; the env level is the
    // holder's OffBoard level(8) / 32767 as of the last update, latched at each start of the slot's sound.
    float env_level_{};
    std::shared_ptr<EnvSendQueue> env_queue_;
    std::uint32_t env_probe_{};
    std::array<std::array<Slot,4>,2> slots_{};
    std::array<std::unique_ptr<skate3::viewer::FrontendSound>,4> banks_{};
    std::vector<std::int32_t> surfaces_;
    std::vector<Material> materials_;
    std::array<std::unordered_map<std::int32_t,PlayerFootstepEq>,2> eq_;
    PlayerFootstepEq default_eq_;
    std::int32_t run_threshold_{},mode_threshold_{};
    std::array<bool,2> was_down_{};
    float level_{},pitch_{1.f},master_{1.f};
    std::array<float,2> prior_pan_{};
    std::uint64_t starts_{};
    // ---- on the audio engine (TU3 FootStepUtils: CreateFootStepSubmixVoice sub_82494188, UpdateSplicerVoice,
    // UpdateFootSplices; skate2-audio offboard.rs `SplicerFootStep`, Wispp, GPL-3.0) ----
    // Each slot keeps its own "FootStep SubMix" voice (stage 4, 7 plug-ins: SubMix, HighPassIir2, LowPassIir2,
    // PeakingIir2, Send -> GlobalEffects' env send, Pan2D1, Send -> the mastering mix; mono up to the panner, six
    // channels after); a start replaces the slot's splice, sets the slot's filters, its env send (OffBoard level 8 as of
    // the last update) and its azimuth, and plays the splice into the voice at volume 0; every update drives the
    // playing splices at the slot's volume factor x the OffBoard level, with one shared update whose pitch Splice::Update
    // scales in place (it compounds from splice to splice, as TU3's UpdateFootSplices passes one record).
    struct EngineSlot { std::optional<rwac::VoiceId> voice; std::optional<rwac::SpliceId> splice; float factor{1.f}; };
    std::array<std::array<EngineSlot,4>,2> e_slots_{};
    bool engine_{};
    static std::optional<rwac::VoiceId> create_footstep_voice(rwac::AudioEngine& e) {
        const auto voice=e.core.create_voice(4,"FootStep SubMix",{
            rwac::PlugInConfig{rwac::kind::SubMix{"FootStep SubMix"},1},
            rwac::PlugInConfig{rwac::kind::HighPassIir2{},1},
            rwac::PlugInConfig{rwac::kind::LowPassIir2{},1},
            rwac::PlugInConfig{rwac::kind::PeakingIir2{},1},
            rwac::PlugInConfig{rwac::kind::Send{},1},
            rwac::PlugInConfig{rwac::kind::Pan2D1{},6}, // INFERRED: the default constructor angles
            rwac::PlugInConfig{rwac::kind::Send{},6},
        });
        if(!voice)return std::nullopt;
        e.core.connect_send(rwac::PluginRef{*voice,4},e.global_effects.reverb_sub_mix());
        e.core.connect_send(rwac::PluginRef{*voice,6},e.master_sub_mix);
        return voice;
    }
    void engine_start(std::size_t foot,std::size_t slot,int bank,int id,const PlayerFootstepEq& eq) {
        if(id<0||(bank!=0&&bank!=1&&bank!=2&&bank!=7))return;
        auto& e=rwac::AudioEngine::get();auto guard=e.lock();
        auto& s=e_slots_[foot][slot];
        if(!s.voice)s.voice=create_footstep_voice(e);
        if(!s.voice)return;
        rwac::release(e,s.splice);
        const auto plug=[&](std::uint8_t i){return rwac::PluginRef{*s.voice,i};};
        e.core.set_attribute(plug(1),0,eq.high);
        e.core.set_attribute(plug(2),0,eq.low);
        e.core.set_attribute(plug(3),0,eq.peak_freq);
        e.core.set_attribute(plug(3),1,eq.peak_gain);
        e.core.set_attribute(plug(3),2,eq.q);
        e.core.set_attribute(plug(4),0,env_level_);
        e.core.set_attribute(plug(5),0,prior_pan_[foot]);
        s.factor=eq.gain;
        s.splice=rwac::play_splice(e,static_cast<std::size_t>(bank),id,plug(0));
        ++starts_;
    }
    static std::uint64_t u64(std::span<const std::uint8_t> b,std::size_t at) {
        return (std::uint64_t(aems_detail::u32(b,at))<<32)|aems_detail::u32(b,at+4);
    }
    int surface(std::uint32_t m)const{return surfaces_.at(std::min(m,94u));}
    bool override_gain(std::uint32_t m,int bucket)const {
        const int s=surface(m);return s!=5&&s!=7&&m<materials_.size()&&materials_[m].enabled&&surface_sound(m,false,bucket,0).second!=-1;
    }
    PlayerFootstepEq eq_record(int bank,int id)const {
        const auto& list=eq_[bank==0?0:1];auto it=list.find(id);return it==list.end()?default_eq_:it->second;
    }
    std::pair<int,int> surface_sound(std::uint32_t m,bool run,int bucket,int layer)const {
        const int s=surface(m);
        if(s==5||s==7){
            constexpr int seven[3][2]={{519,518},{959,961},{960,962}};
            constexpr int five[3][2]={{323,324},{455,458},{459,460}};
            const int row=bucket>1?0:run?2:1;
            return {s==7?0:1,s==7?seven[row][layer]:five[row][layer]};
        }
        if(layer||m>=materials_.size()||!materials_[m].enabled)return {0,-1};
        const auto& r=materials_[m];
        return {r.kind,r.kind==2?r.ids[run?1:0]:r.kind==0||r.kind==1?r.ids[bucket>1?2:run?1:0]:0};
    }
    void start(std::size_t foot,std::size_t slot,int bank,int id,PlayerFootstepEq eq) {
        if(engine_){engine_start(foot,slot,bank,id,eq);return;}
        const int b=bank==7?3:bank;
        if(id<0||b<0||b>=4||!banks_[b])return;
        auto& dst=slots_[foot][slot];dst=Slot{};dst.eq=eq;dst.env=env_level_;
        banks_[b]->render(id,1.f,1.f,prior_pan_[foot]);
        dst.pcm=banks_[b]->float_pcm();
        for(int c=0;c<2;++c){dst.hp[c].prepare(eq.high);dst.lp[c].prepare(eq.low);dst.peak[c].prepare(eq);}
        ++starts_;
    }
public:
    PlayerFootstepSplice(const std::filesystem::path& db_big,const std::filesystem::path& audiofiles,const std::filesystem::path& root) {
        using namespace collision_asset_detail;
        const auto collision=load_collision_audio_tuning(db_big);surfaces_=collision.surface_footstep;
        const auto db_shared = skate3::assets::shared_attrib_database(db_big); const auto& db = *db_shared;
        const auto* owner=db.find_collection(0xC1831BDB6CB1B1EAull,0x1ABD2984D7248589ull);
        run_threshold_=word(db,owner,0x729D6290FB6A8E3Bull);mode_threshold_=word(db,owner,0xE82237E2D18B5C5Full);
        if(!value(db,owner,0x729D6290FB6A8E3Bull)||!value(db,owner,0xE82237E2D18B5C5Full))throw std::runtime_error("db.big: missing footstep mode thresholds");
        materials_.resize(collision.materials.size());
        for(std::size_t i=0;i<materials_.size();++i){
            auto& r=materials_[i];const auto& c=collision.materials[i];
            const auto* mat=db.find_collection(kMaterialClass,collision_detail::kMaterialKeys[i]);
            r.kind=c.kind;r.enabled=word(db,mat,0xB1CF62EA632CF13Full)!=0;
            r.gain=word(db,mat,0x37320DF00471F91Aull);r.landing_gain=word(db,mat,0x9D6068AB16703650ull);
            r.ids={c.ids[1],c.ids[4],c.ids[5]};
        }
        const auto read_eq=[&](const skate3::assets::AttribCollection* c){
            if(!c)throw std::runtime_error("db.big: missing footstep submix EQ record");
            PlayerFootstepEq e;
            e.gain=real(db,c,0x411D1D4CE3AFA346ull);e.q=real(db,c,0xDE9BF5C10AB2C866ull);
            e.peak_gain=real(db,c,0x7D3294EC1C443CBDull);e.peak_freq=real(db,c,0x805ABC23217FAC46ull);
            e.low=real(db,c,0x79D8AB26EA217567ull);e.high=real(db,c,0x4E0F00838F472B4Aull);return e;
        };
        default_eq_=read_eq(db.find_collection(0x370AF2704BFA6866ull,kDefault));
        const std::uint64_t fields[2]={0x60B043CCA6F211C3ull,0xCA945189654051D3ull};
        for(int list=0;list<2;++list){
            auto* v=value(db,owner,fields[list]);if(!v||!v->array)throw std::runtime_error("db.big: missing footstep EQ sound table");
            for(auto bytes:v->array->items){
                if(bytes.size()!=32)throw std::runtime_error("db.big: invalid tCollisionSpliceAttribute");
                eq_[list].emplace(aems_detail::i32(bytes,0),read_eq(db.find_collection(u64(bytes,8),u64(bytes,16))));
            }
        }
        constexpr const char* names[4]={"Skate_Collisions","Skate_Metal","HOM_Set_1","sk8_foley"};
        if(!rwac::AudioEngine::enabled())for(int b=0;b<4;++b){ // the old renderer's decoded banks; the engine plays the retail ones below
            const auto decoded=b==3?root/"sk8_foley":root/"collision-banks"/names[b];
            banks_[b]=std::make_unique<skate3::viewer::FrontendSound>(audiofiles,decoded,std::string("data/audio/")+names[b]+".bnk");
        }
        if(rwac::AudioEngine::enabled()){ // the foot-strike splices on the audio engine (splice bank slots 0, 1, 2, 7)
            auto& e=rwac::AudioEngine::get();
            {
                auto guard=e.lock();
                engine_=e.open_game_audio(audiofiles)&&e.splice_bank(0,"data/audio/Skate_Collisions.bnk")&&e.splice_bank(7,"data/audio/sk8_foley.bnk");
                if(engine_){e.splice_bank(1,"data/audio/Skate_Metal.bnk");e.splice_bank(2,"data/audio/HOM_Set_1.bnk");}
            }
            if(engine_)e.start_output();
        }
    }
    ~PlayerFootstepSplice(){
        if(!engine_)return;
        auto& e=rwac::AudioEngine::get();auto guard=e.lock();
        for(auto& foot:e_slots_)for(auto& s:foot){rwac::release(e,s.splice);if(s.voice)e.core.release_voice(*s.voice);s=EngineSlot{};}
    }
    void update(bool local,const std::array<bool,2>& down,std::array<std::uint32_t,2> material,int walk,int bucket,int code,
                const MixMapRuntime& mix,float master) {
        for(auto& m:material)if(m==143)m=3;
        const bool run=walk>run_threshold_,mode=walk>=mode_threshold_,uneven=code!=1&&code!=3&&code!=5;
        constexpr int steps[2][2][7]={{{86,82,86,91,86,78,75},{87,83,87,91,107,79,110}},{{107,102,105,105,105,99,101},{104,103,104,106,104,100,100}}};
        for(std::size_t foot=0;foot<2;++foot)if(local&&down[foot]&&!was_down_[foot]){
            for(auto& slot:slots_[foot])slot=Slot{};
            if(engine_){auto& e=rwac::AudioEngine::get();auto guard=e.lock();for(auto& s:e_slots_[foot])rwac::release(e,s.splice);}
            const auto m=material[foot];auto [bank,id]=surface_sound(m,run,bucket,0);
            if(id!=-1){
                auto e=eq_record(bank,id);if(override_gain(m,bucket))e.gain=float(bucket>1?materials_[m].landing_gain:materials_[m].gain)*std::bit_cast<float>(0x38000100u);
                start(foot,0,bank,id,e);auto [bank1,id1]=surface_sound(m,run,bucket,1);if(id1!=-1)start(foot,1,bank1,id1,eq_record(bank1,id1));
            }
            const int s=surface(m);
            if(s>=1&&s<=7)start(foot,2,7,steps[mode][uneven][s-1],PlayerFootstepEq{});
            if(s==3||s==4)start(foot,3,0,mode&&uneven?(s==3?522:523):(s==3?963:964),PlayerFootstepEq{});
        }
        was_down_=down;
        constexpr std::uint32_t key=0x40010090u;
        level_=float(mix.level(key,override_gain(material[0],bucket)?11:7))*std::bit_cast<float>(0x38000100u);
        pitch_=float(mix.pitch_4096(key,1))*std::bit_cast<float>(0x39800000u);master_=master;
        prior_pan_.fill(float(mix.raw(key,0))*std::bit_cast<float>(0x3BB40000u));
        env_level_=float(std::clamp(mix.level(key,8),0,32767))*std::bit_cast<float>(0x38000100u);
        if(engine_){ // UpdateFootSplices: collision then foot-push splice of each index, right foot then left
            auto& e=rwac::AudioEngine::get();auto guard=e.lock();
            rwac::SpliceUpdateParams update{};
            update.pitch=pitch_;update.az=0.f;update.delta=1.f/60.f;update.spread=1.f;update.time_stretch=1.f;
            for(auto& foot:e_slots_)for(std::size_t order:{0u,2u,1u,3u}){
                auto& s=foot[order];
                if(!s.splice)continue;
                if(!e.splicer.is_playing(*s.splice)){rwac::release(e,s.splice);continue;}
                update.vol=s.factor*level_;
                e.splicer.update_splice(e.core,*s.splice,update);
            }
        }
    }
    // HOST stereo fold-down of the renderer's FL FR FC LFE BL BR, LFE omitted.
    // Retail has per-slot mono submix before 5.1 Pan2D; the stereo host folds
    // the already-panned linear stream. HOST: the env send taps the filtered L + R (the mono submix signal before its
    // panner is not available once the Splice PCM is rendered panned).
    void render(std::array<float,kAemsFlipBlockSamples>& out) {
        if(engine_)return;
        if(!env_queue_&&env_probe_++%64u==0u)if(const auto bus=SharedEnvBus::current())env_queue_=bus->register_producer();
        env_detail::Mono env{};
        for(auto& foot:slots_)for(std::size_t order:{0u,2u,1u,3u}){
            auto& s=foot[order];const auto frames=s.pcm.size()/6;
            for(std::size_t i=0;i<kAemsFlipBlockFrames&&s.cursor+1<double(frames);++i){
                const auto a=std::size_t(s.cursor),b=a+1;const float f=float(s.cursor-double(a));
                float channels[6];for(int c=0;c<6;++c)channels[c]=std::fma(s.pcm[b*6+c]-s.pcm[a*6+c],f,s.pcm[a*6+c]);
                const float stereo[2]={channels[0]+0.7071067811865475f*(channels[2]+channels[4]),channels[1]+0.7071067811865475f*(channels[2]+channels[5])};
                for(int c=0;c<2;++c){const float x=s.peak[c].process(s.lp[c].process(s.hp[c].process(stereo[c],i),i),i)*s.eq.gain*level_*master_;out[i*2+c]+=x;env[i]+=x*s.env;}
                s.cursor+=pitch_;
            }
            if(s.cursor+1>=double(frames)){s.pcm.clear();s.cursor=0;}
        }
        if(env_queue_)env_queue_->push(env);
    }
    std::uint64_t starts()const{return starts_;}
};
} // namespace skate3::viewer::audio


