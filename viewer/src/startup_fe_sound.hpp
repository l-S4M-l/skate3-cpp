// Original TU3 front-end one-shot (Audio.PlaySound): an `fe` vault record plays its
// sk8_menu Splice sound. Evidence and provenance: docs/rendering/STARTUP.md.
// RECOVERED (reference reading of TU3, addresses are facts): fe record +8 sound id,
// +4 level (sub_824955B8); block [level*volume,1,0,dt,1,1] (sub_824958F0); Splice start /
// voices / per-frame step (sub_82975700, 829757D0, 82975A60, 82975CC8, 82976860);
// fade curves 82976FF0; Rsp0 linear resampler; Pan2D1 constant-power mono panning.
// INFERRED/HOST: APT constant FE_SOUND_<X> -> record <x> (native lookup untraced; holds
// for 47/52 authored constants); Master volume word = free-skate MixMap output 0
// (14568/32767), the FE MixMap state is unrecovered; CRT rand() seed 1 at boot;
// 256-sample audio frames; output through Windows waveOut 5.1.
#pragma once
#include "skate3/assets/big_archive.hpp"
#include "skate3/io/long_path.hpp"
#include "audio_capture.hpp"
#include "audio_device.hpp"
#include <windows.h>
#include <mmreg.h>
#include <mmsystem.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <list>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::viewer {

class FrontendSound {
    struct Member { std::uint16_t sample{}; float gain{}, pitch{}, rate2{}, pan{}, delay{}, start{}, length{}, fade_in{}, fade_out{}; std::uint8_t curve{}; float spread{}, pitch_rand{}, delay_rand{}, probability{}; };
    struct Group { std::uint8_t mode{}; std::uint32_t state{}; std::vector<Member> members; };
    struct Record { float gain{}, pitch_base{}, pitch_rand{}; std::vector<Group> groups; };
    struct Container { std::uint8_t mode{}; std::uint32_t state{}; std::vector<std::uint16_t> ids; };
    struct Pcm { std::uint32_t rate{}; std::vector<float> mono; };
    std::vector<Record> records_; std::vector<Container> containers_;
    std::shared_ptr<std::vector<Pcm>> samples_=std::make_shared<std::vector<Pcm>>();
    std::uint32_t rng_=1;
    // One output per started one-shot so sounds overlap (retail's front-end object has 10 slots).
    struct Output { HWAVEOUT out=nullptr; WAVEHDR header{}; std::vector<std::int16_t> pcm; };
    std::list<Output> playing_; std::vector<std::int16_t> pcm_;
    std::vector<float> float_pcm_;
    std::vector<std::uint16_t> last_selected_samples_;
    static void close(Output& o){if(!o.out)return;s3_waveOutReset(o.out);if(o.header.dwFlags&WHDR_PREPARED)s3_waveOutUnprepareHeader(o.out,&o.header,sizeof(o.header));s3_waveOutClose(o.out);o.out=nullptr;}

    static std::uint32_t u32(const std::vector<std::uint8_t>& d,std::size_t o){if(o+4>d.size())throw std::runtime_error("SPLC: truncated");return (std::uint32_t(d[o])<<24)|(std::uint32_t(d[o+1])<<16)|(std::uint32_t(d[o+2])<<8)|d[o+3];}
    static std::uint16_t u16(const std::vector<std::uint8_t>& d,std::size_t o){return static_cast<std::uint16_t>((d.at(o)<<8)|d.at(o+1));}
    static float f32(const std::vector<std::uint8_t>& d,std::size_t o){const auto v=u32(d,o);float f;std::memcpy(&f,&v,4);return f;}
    // sub_82F4EAF0: the MS CRT LCG; unit() = rand() * 2^-15 as single precision.
    std::uint32_t next(){rng_=rng_*214013u+2531011u;return (rng_>>16)&0x7fff;}
    float unit(){return static_cast<float>(static_cast<double>(next()))*0x1p-15f;}
    // sub_82976DD8: pick with mode 0 random, 2 shuffled halves, else sequential.
    std::uint8_t pick(std::uint8_t count,std::uint8_t mode,std::uint32_t& state){
        if(count==1)return 0;
        if(mode==0)return static_cast<std::uint8_t>(static_cast<int>(unit()*count));
        if(mode!=2){if(!count)return 0;state=static_cast<std::uint32_t>(static_cast<std::int32_t>(state)+1)%count;return static_cast<std::uint8_t>(state);}
        const std::uint32_t parity=state&1,mask=state>>16,half=count>>1,size=half+((parity&&(count&1))?1u:0u);
        const auto start=static_cast<std::uint32_t>(static_cast<int>(static_cast<float>(static_cast<double>(next()))*0x1p-15f*float(size+1)));
        if(!size)return 0;
        for(std::uint32_t k=0;k<size;++k){const auto idx=(k+start)%size;const auto bit=1u<<idx;if(!(bit&mask))continue;
            auto rest=mask&~bit;auto p=parity;if(!rest){p=parity?0u:1u;const auto other=half+((p&&(count&1))?1u:0u);rest=(1u<<other)-1u;}
            state=(rest<<16)|p;return static_cast<std::uint8_t>(parity*half+idx);}
        return 0;
    }
    static float curve(std::uint8_t kind,float x){
        x=std::clamp(x,0.f,1.f);const float k=std::bit_cast<float>(0x3FC90FD0u);
        switch(kind){case 0:return 1.f-std::cos(x*k);case 1:{const float v=1.f-std::cos(x*k);return v*v;}case 2:return x;
            case 3:return std::cos((x-1.f)*k);case 4:{const float v=std::cos((x-1.f)*k);return v*v;}default:return x;}
    }
    static float fade(const Member& m,float elapsed,float gain){
        if(m.fade_in!=0.f&&elapsed<m.fade_in)return gain*curve(m.curve,(elapsed-m.start)/(m.fade_in-m.start));
        if(m.fade_out!=0.f&&elapsed>m.fade_out)return gain*curve(m.curve,1.f-(elapsed-m.fade_out)/(m.length-m.fade_out));
        return gain;
    }
    // Pan2D1, mono source on the speaker circle (distance 1, focus 1, level 1): gains on
    // L, C, R, Ls, Rs for azimuth A degrees (positive = right; internal angle = -A).
    static std::array<double,5> pan(double azimuth){
        double theta=-azimuth;while(theta<-30)theta+=360;while(theta>=330)theta-=360;
        int ia,ib;double alpha,beta;
        if(theta<30){ia=2;alpha=-30;ib=0;beta=30;}else if(theta<110){ia=0;alpha=30;ib=3;beta=110;}
        else if(theta<250){ia=3;alpha=110;ib=4;beta=250;}else{ia=4;alpha=250;ib=2;beta=330;}
        const double rad=3.14159265358979323846/180.,span=std::sin((beta-alpha)*rad);
        double a=std::sin((beta-theta)*rad)/span,b=std::sin((theta-alpha)*rad)/span;std::array<double,5> g{};
        if(ia==2&&ib==0){const double share=std::min(a,b);a-=share;b-=share;g[1]=std::sqrt(3.)*share;}
        g[ia]+=a;g[ib]+=b;double norm=0;for(double v:g)norm+=v*v;norm=std::sqrt(norm);if(norm>0)for(double& v:g)v/=norm;return g;
    }
    static Pcm load_wav(const std::filesystem::path& path){
        skate3::io::ifstream f(path,std::ios::binary);if(!f)throw std::runtime_error("Missing decoded Splice sample "+path.string());
        std::vector<std::uint8_t> b=skate3::io::read_rest(f);auto le=[&](std::size_t o){return std::uint32_t(b.at(o))|(std::uint32_t(b.at(o+1))<<8)|(std::uint32_t(b.at(o+2))<<16)|(std::uint32_t(b.at(o+3))<<24);};
        if(b.size()<12||std::memcmp(b.data(),"RIFF",4)||std::memcmp(b.data()+8,"WAVE",4))throw std::runtime_error("Invalid decoded sample "+path.string());
        Pcm pcm;std::uint32_t channels=0,bits=0;
        for(std::size_t at=12;at+8<=b.size();){const auto size=le(at+4);const std::string tag(reinterpret_cast<const char*>(b.data()+at),4);
            if(tag=="fmt "){channels=b.at(at+10)|(b.at(at+11)<<8);pcm.rate=le(at+12);bits=b.at(at+22)|(b.at(at+23)<<8);}
            else if(tag=="data"){if(channels!=1||bits!=16)throw std::runtime_error("Front-end sample is not mono PCM16: "+path.string());
                for(std::size_t i=0;i+1<size&&at+9+i<b.size();i+=2)pcm.mono.push_back(static_cast<std::int16_t>(b[at+8+i]|(b[at+9+i]<<8))/32768.f);}
            at+=8+size+(size&1);}
        if(!pcm.rate||pcm.mono.empty())throw std::runtime_error("Empty decoded sample "+path.string());return pcm;
    }
public:
    struct SpliceParams {
        float gain{}, pitch{1.f}, azimuth{};
        float environment_send{};
    };

    // A selected Splice instance. Bank selection/randomisation happens once in
    // start_playback(); samples stay shared even if the FrontendSound is destroyed.
    // update() advances the owner's control clock; render_block() only advances
    // sample positions and adds FL FR FC LFE BL BR float PCM to the destination.
    // The caller serializes update/render access and supplies zeroed mix buffers.
    class SplicePlayback {
        friend class FrontendSound;
        struct Voice {
            Member m;
            float pitch{}, spread{1.f}, delay{-1.f}, elapsed{}, last{};
            bool playing{}, done{};
            double position{};
            std::uint32_t step{};
        };
        std::shared_ptr<const std::vector<Pcm>> samples_;
        std::vector<Voice> voices_;
        std::vector<std::uint16_t> selected_samples_;
        SpliceParams params_;
        float record_gain_{1.f}, record_pitch_{1.f};

        SplicePlayback(std::shared_ptr<const std::vector<Pcm>> samples, SpliceParams params)
            : samples_(std::move(samples)), params_(params) {}
        static std::uint32_t step(float ratio) {
            const double value=std::round(double(ratio)*65536.);
            return std::isfinite(value) && value>0.
                ? static_cast<std::uint32_t>(std::min(value,262144.)) : 0u;
        }
        void begin(Voice& v,float rate) {
            v.playing=true;v.elapsed=v.m.start;
            const auto sample_rate=(*samples_)[v.m.sample].rate;
            v.position=v.m.start!=0.f?std::floor(double(v.m.pitch/v.m.rate2)*v.m.start*sample_rate)*65536.:0.;
            v.step=step(float(float(sample_rate)/48000.f)*rate);
        }
    public:
        SplicePlayback(SplicePlayback&&)=default;
        SplicePlayback& operator=(SplicePlayback&&)=default;
        SplicePlayback(const SplicePlayback&)=delete;
        SplicePlayback& operator=(const SplicePlayback&)=delete;
        bool alive() const {
            return std::any_of(voices_.begin(),voices_.end(),[](const Voice& v){return !v.done;});
        }
        const std::vector<std::uint16_t>& selected_samples() const {return selected_samples_;}
        void update(SpliceParams params,float dt) {
            params_=params;
            const float delta=std::isfinite(dt)&&dt>0.f?dt:0.f;
            const float rate=record_pitch_*params_.pitch;
            for(auto& v:voices_){
                if(v.done)continue;
                if(!v.playing){
                    if(v.delay>0.f){v.delay-=delta;if(v.delay>0.f)continue;}
                    begin(v,v.pitch*rate);
                }else{
                    v.elapsed=std::fma(v.last,delta,v.elapsed);v.last=rate;
                    const float limit=std::fma(v.m.pitch/v.pitch,v.m.length,std::bit_cast<float>(0x3E23D70Au));
                    if(limit<v.elapsed){v.done=true;continue;}
                    v.step=step(float(float((*samples_)[v.m.sample].rate)/48000.f)*(v.pitch*rate));
                }
            }
        }
        void render_block(float* mix,std::size_t frames) {
            if(!mix||!samples_)return;
            constexpr float W=std::bit_cast<float>(0x377FFC9Cu);
            constexpr std::array<int,5> to{0,2,1,4,5};
            const float gain=params_.gain*record_gain_;
            for(auto& v:voices_){
                if(v.done||!v.playing)continue;
                const auto& pcm=(*samples_)[v.m.sample];
                const float g=fade(v.m,v.elapsed,(v.m.gain*v.spread)*gain);
                const auto speakers=pan((v.m.pan==-127.f?0.:double(v.m.pan))+double(params_.azimuth));
                for(std::size_t i=0;i<frames;++i){
                    const auto at=static_cast<std::size_t>(v.position/65536.);
                    if(at+1>=pcm.mono.size()){v.done=true;break;}
                    const float frac=static_cast<float>(std::fmod(v.position,65536.));
                    const float s=std::fma(pcm.mono[at+1]-pcm.mono[at],frac*W,pcm.mono[at])*g;
                    for(int c=0;c<5;++c)mix[i*6+to[c]]+=static_cast<float>(speakers[c])*s;
                    v.position+=v.step;
                }
            }
        }
    };

    // bank: data/audio/sk8_menu.bnk from the owned audiofiles.big; decoded: the folder
    // tools/prepare_startup_audio.py wrote (sample n = <n>.wav).
    FrontendSound(const std::filesystem::path& audiofiles,const std::filesystem::path& decoded,
                  std::string_view bank_member="data/audio/sk8_menu.bnk"){
        skate3::assets::BigArchive big(audiofiles);const auto* entry=big.find(bank_member);
        if(!entry)throw std::runtime_error("Original Splice bank is missing from audiofiles.big: "+std::string(bank_member));const auto d=big.read(*entry);
        if(d.size()<60||std::memcmp(d.data(),"SPLC",4))throw std::runtime_error(std::string(bank_member)+" is not an SPLC bank");
        const auto table=60+u32(d,8),records=u32(d,12),containers=u32(d,16),samples=u32(d,24);
        if(u32(d,20))throw std::runtime_error("SPLC bank with extras");
        const std::size_t container_base=60+36*std::size_t(records);
        for(std::uint32_t c=0;c<containers;++c){const auto at=container_base+72*c;Container k;k.state=u32(d,at);k.mode=d.at(at+69);for(std::uint8_t i=0;i<d.at(at+68);++i)k.ids.push_back(u16(d,at+4+2*i));containers_.push_back(std::move(k));}
        std::size_t cursor=container_base+72*std::size_t(containers);
        for(std::uint32_t r=0;r<records;++r){const auto at=60+36*std::size_t(r);if(u16(d,at+4)!=r)throw std::runtime_error("SPLC record id mismatch");
            Record rec;rec.gain=f32(d,at+8);rec.pitch_base=f32(d,at+12);rec.pitch_rand=f32(d,at+16);
            for(std::uint8_t g=0;g<d.at(at+7);++g){Group group;group.state=u32(d,cursor+4);const auto count=d.at(cursor+8);group.mode=d.at(cursor+9);cursor+=12;
                for(std::uint8_t m=0;m<count;++m,cursor+=72){Member e;e.sample=u16(d,cursor);if(e.sample>=samples)throw std::runtime_error("SPLC member names a missing sample");
                    e.gain=f32(d,cursor+4);e.pitch=f32(d,cursor+8);e.rate2=f32(d,cursor+12);e.pan=f32(d,cursor+16);e.delay=f32(d,cursor+20);e.start=f32(d,cursor+24);e.length=f32(d,cursor+28);
                    e.fade_in=f32(d,cursor+32);e.fade_out=f32(d,cursor+36);e.curve=d.at(cursor+40)&15;e.spread=f32(d,cursor+44);e.pitch_rand=f32(d,cursor+48);e.delay_rand=f32(d,cursor+52);e.probability=f32(d,cursor+64);
                    group.members.push_back(e);}
                rec.groups.push_back(std::move(group));}
            records_.push_back(std::move(rec));}
        if(cursor!=table)throw std::runtime_error("SPLC patch tree does not end at the sample table");
        for(std::uint32_t n=0;n<samples;++n)samples_->push_back(load_wav(decoded/(std::to_string(n)+".wav")));
    }
    FrontendSound(const FrontendSound&)=delete;FrontendSound& operator=(const FrontendSound&)=delete;
    ~FrontendSound(){stop();}
    void stop(){for(auto& o:playing_)close(o);playing_.clear();}
    const std::vector<std::uint16_t>& last_selected_samples() const { return last_selected_samples_; }

    // Selection is performed on the owner thread, preserving the bank's shuffle
    // and random stream. Subsequent owner updates never select new samples.
    SplicePlayback start_playback(std::uint32_t id,SpliceParams initial) {
        SplicePlayback playback(samples_,initial);
        last_selected_samples_.clear();
        if(records_.empty())return playback;
        std::size_t record;
        if(id<records_.size())record=id;
        else if(id<records_.size()+containers_.size()){auto& c=containers_[id-records_.size()];const auto k=pick(static_cast<std::uint8_t>(c.ids.size()),c.mode,c.state);record=std::min<std::size_t>(c.ids.at(k),records_.size()-1);}
        else record=records_.size()-1;
        auto& rec=records_[record];
        for(auto& group:rec.groups){const auto k=pick(static_cast<std::uint8_t>(group.members.size()),group.mode,group.state);const auto& m=group.members[std::min<std::size_t>(k,group.members.size()-1)];
            if(unit()>m.probability)continue;
            playback.selected_samples_.push_back(m.sample);playback.voices_.push_back({m});}
        playback.record_gain_=rec.gain;
        playback.record_pitch_=std::fma(unit(),rec.pitch_rand,rec.pitch_base);
        for(auto& v:playback.voices_){const auto& m=v.m;const float x=std::fma(unit(),2.f,-1.f);
            v.spread=x>0.f?(m.spread==0.f?4.f:std::fma(1.f/(1.f-(1.f-m.spread))-1.f,x,1.f)):-((x*-1.f)*(1.f-m.spread)-1.f);
            v.pitch=std::fma(unit(),m.pitch_rand,m.pitch);v.last=v.pitch;v.delay=m.delay;if(m.delay_rand!=0.f)v.delay=std::fma(unit(),m.delay_rand,v.delay);}
        // Voices with no delay begin with the owner's start block (no record gain / factor yet).
        for(auto& v:playback.voices_)if(v.delay==0.f)playback.begin(v,v.pitch*initial.pitch);
        last_selected_samples_=playback.selected_samples_;
        return playback;
    }

    // Fixed-control convenience renderer for existing one-shot callers. Uses the
    // same persistent engine and 256-frame update order as the former renderer.
    double render(std::uint32_t id,float block_gain,float pitch_scale=1.f,float pan_offset=0.f){
        constexpr std::size_t kBlock=256;constexpr float kDt=float(kBlock)/48000.f;
        const SpliceParams params{block_gain,pitch_scale,pan_offset,0.f};
        auto playback=start_playback(id,params);
        std::vector<float> mix;
        for(std::size_t frame=0;playback.alive()&&frame<48000u*30u/kBlock;++frame){
            std::array<float,kBlock*6> block{};
            playback.update(params,kDt);
            playback.render_block(block.data(),kBlock);
            mix.insert(mix.end(),block.begin(),block.end());
        }
        pcm_.resize(mix.size());for(std::size_t i=0;i<mix.size();++i)pcm_[i]=static_cast<std::int16_t>(std::lround(std::clamp(mix[i],-1.f,32767.f/32768.f)*32768.f));
        float_pcm_=std::move(mix); return double(float_pcm_.size())/6./48000.;
    }
    // Plays the last render; finished outputs are released here.
    void play(const char* capture_label = "splice_one_shots"){
        for(auto it=playing_.begin();it!=playing_.end();)if(it->header.dwFlags&WHDR_DONE){close(*it);it=playing_.erase(it);}else ++it;
        if(pcm_.empty())return;
        skate3::viewer::audio::AudioCapture::get().one_shot(pcm_.data(),pcm_.size()/6,6,capture_label);
        auto& o=playing_.emplace_back();o.pcm=pcm_;
        WAVEFORMATEXTENSIBLE format{};format.Format.wFormatTag=WAVE_FORMAT_EXTENSIBLE;format.Format.nChannels=6;format.Format.nSamplesPerSec=48000;format.Format.wBitsPerSample=16;
        format.Format.nBlockAlign=12;format.Format.nAvgBytesPerSec=48000*12;format.Format.cbSize=22;format.Samples.wValidBitsPerSample=16;format.dwChannelMask=0x3f;
        format.SubFormat={1,0,0x0010,{0x80,0,0,0xaa,0,0x38,0x9b,0x71}};
        if(s3_waveOutOpen(&o.out,WAVE_MAPPER,&format.Format,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR)throw std::runtime_error("Cannot open front-end audio output (use --mute)");
        o.header.lpData=reinterpret_cast<LPSTR>(o.pcm.data());o.header.dwBufferLength=static_cast<DWORD>(o.pcm.size()*2);
        if(s3_waveOutPrepareHeader(o.out,&o.header,sizeof(o.header))!=MMSYSERR_NOERROR)throw std::runtime_error("Cannot prepare front-end audio");
        if(s3_waveOutWrite(o.out,&o.header,sizeof(o.header))!=MMSYSERR_NOERROR)throw std::runtime_error("Cannot play front-end audio");
    }
    const std::vector<std::int16_t>& pcm()const{return pcm_;}
    const std::vector<float>& float_pcm()const{return float_pcm_;}
    // Applies a bus effect to the last render before play().
    template<class F>void filter_last(F&& f){f(float_pcm_);pcm_.resize(float_pcm_.size());
        for(std::size_t i=0;i<float_pcm_.size();++i)pcm_[i]=static_cast<std::int16_t>(std::lround(std::clamp(float_pcm_[i],-1.f,32767.f/32768.f)*32768.f));}
};

// The press-start ambience bed. RECOVERED: backend -> audio-mode table 83026088 (29 x 24 bytes,
// record key at +16) gives backend 22 record 45CD33B77C942951 whose field 79948D742323546E = 10;
// 8248AA10 stores it at audio system +1196. The constructor sets +1204 = 1; 82495D54 clears it
// when `titlescreen_start` plays (Start). While +1204 && +1196 == 10, 824D3E40 forces ambience
// zone 5EADF1818A721AF9: bed 23 (`23_Press_start_screen`, 5 ch), volume 1.0, fade-in time_b 1.0 s,
// fade-out time_a 1.0 s; zone phase machine 824D3C28/824D3FE0/824D41E0 (linear fade timers).
// RECOVERED (Rust reference, retail-checked in four zones): Ambience MixMap bed output -11 dB.
// INFERRED: the MixMap input->gain mapping of the fade is linear; bed low-pass/pitch outputs not
// modelled (retail is ~5 dB lower above 600 Hz). HOST: looping waveOut buffers, 5.0 -> 5.1 layout.
class AmbienceBed {
    std::vector<std::int16_t> loop_, fade_in_; std::size_t frames_=0; float fade_in_s_=0,fade_out_s_=0;
    HWAVEOUT out_=nullptr; std::array<WAVEHDR,4> headers_{}; std::vector<std::int16_t> tail_; bool fading_=false;
    void release(){if(!out_)return;s3_waveOutReset(out_);for(auto& h:headers_)if(h.dwFlags&WHDR_PREPARED)s3_waveOutUnprepareHeader(out_,&h,sizeof(h));s3_waveOutClose(out_);out_=nullptr;headers_={};}
    void queue(std::size_t slot,std::int16_t* data,std::size_t samples,bool loop){
        auto& h=headers_[slot];h={};h.lpData=reinterpret_cast<LPSTR>(data);h.dwBufferLength=static_cast<DWORD>(samples*2);
        if(loop){h.dwFlags=WHDR_BEGINLOOP|WHDR_ENDLOOP;h.dwLoops=0xFFFFFFFFu;}
        if(s3_waveOutPrepareHeader(out_,&h,sizeof(h))!=MMSYSERR_NOERROR||s3_waveOutWrite(out_,&h,sizeof(h))!=MMSYSERR_NOERROR)throw std::runtime_error("Cannot queue press-start ambience");
    }
public:
    AmbienceBed(const std::filesystem::path& wav,float volume,float fade_in,float fade_out):fade_in_s_(fade_in),fade_out_s_(fade_out){
        skate3::io::ifstream f(wav,std::ios::binary);if(!f)throw std::runtime_error("Missing decoded press-start bed "+wav.string()+" (run tools/prepare_startup_audio.py)");
        std::vector<std::uint8_t> b=skate3::io::read_rest(f);auto le=[&](std::size_t o){return std::uint32_t(b.at(o))|(std::uint32_t(b.at(o+1))<<8)|(std::uint32_t(b.at(o+2))<<16)|(std::uint32_t(b.at(o+3))<<24);};
        std::uint32_t channels=0,rate=0,bits=0;const std::uint8_t* data=nullptr;std::size_t bytes=0;
        for(std::size_t at=12;at+8<=b.size();){const auto size=le(at+4);const std::string tag(reinterpret_cast<const char*>(b.data()+at),4);
            if(tag=="fmt "){channels=b.at(at+10)|(b.at(at+11)<<8);rate=le(at+12);bits=b.at(at+22)|(b.at(at+23)<<8);}
            else if(tag=="data"){data=b.data()+at+8;bytes=std::min<std::size_t>(size,b.size()-at-8);}
            at+=8+size+(size&1);}
        if(channels!=5||rate!=48000||bits!=16||!data)throw std::runtime_error("Press-start bed is not 5-channel 48 kHz PCM16");
        frames_=bytes/10;const float gain=volume*std::pow(10.f,-11.f/20.f);
        const std::array<int,5> to{0,2,1,4,5}; // L C R Ls Rs -> FL FR FC LFE BL BR slots
        loop_.assign(frames_*6,0);
        for(std::size_t i=0;i<frames_;++i)for(int c=0;c<5;++c){std::int16_t s;std::memcpy(&s,data+(i*5+c)*2,2);loop_[i*6+to[c]]=static_cast<std::int16_t>(std::lround(s*gain));}
        const auto in=std::min(frames_,static_cast<std::size_t>(fade_in*48000.f));fade_in_.assign(loop_.begin(),loop_.begin()+in*6);
        for(std::size_t i=0;i<in;++i){const float g=float(i)/float(in);for(int c=0;c<6;++c)fade_in_[i*6+c]=static_cast<std::int16_t>(std::lround(fade_in_[i*6+c]*g));}
    }
    AmbienceBed(const AmbienceBed&)=delete;AmbienceBed& operator=(const AmbienceBed&)=delete;
    ~AmbienceBed(){release();}
    double seconds()const{return double(frames_)/48000.;}
    // Silent -> FadeIn: the first time_b seconds fade in, the rest of the stream follows, then the
    // whole stream loops.
    void start(){
        release();fading_=false;
        WAVEFORMATEXTENSIBLE format{};format.Format.wFormatTag=WAVE_FORMAT_EXTENSIBLE;format.Format.nChannels=6;format.Format.nSamplesPerSec=48000;format.Format.wBitsPerSample=16;
        format.Format.nBlockAlign=12;format.Format.nAvgBytesPerSec=48000*12;format.Format.cbSize=22;format.Samples.wValidBitsPerSample=16;format.dwChannelMask=0x3f;
        format.SubFormat={1,0,0x0010,{0x80,0,0,0xaa,0,0x38,0x9b,0x71}};
        if(s3_waveOutOpen(&out_,WAVE_MAPPER,&format.Format,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR)throw std::runtime_error("Cannot open press-start ambience output (use --mute)");
        queue(0,fade_in_.data(),fade_in_.size(),false);
        queue(1,loop_.data()+fade_in_.size(),loop_.size()-fade_in_.size(),false);
        queue(2,loop_.data(),loop_.size(),true);
    }
    // Steady/FadeIn -> FadeOut: fade linearly over time_a from the current stream position, then stop.
    void fade_out(){
        if(!out_||fading_)return;fading_=true;MMTIME t{};t.wType=TIME_SAMPLES;s3_waveOutGetPosition(out_,&t,sizeof(t));
        std::size_t pos=t.wType==TIME_SAMPLES?static_cast<std::size_t>(t.u.sample)%frames_:0;
        // A change during FadeIn waits for it to end (824D3FE0); Start is gated > 1.5 s after the
        // screen opens, past the 1 s fade-in, so the fade-out always starts from full level.
        const auto n=static_cast<std::size_t>(fade_out_s_*48000.f);tail_.assign(n*6,0);
        for(std::size_t i=0;i<n;++i){const float g=1.f-float(i)/float(std::max<std::size_t>(n,1));const auto at=((pos+i)%frames_)*6;for(int c=0;c<6;++c)tail_[i*6+c]=static_cast<std::int16_t>(std::lround(loop_[at+c]*g));}
        s3_waveOutReset(out_);for(auto& h:headers_)if(h.dwFlags&WHDR_PREPARED)s3_waveOutUnprepareHeader(out_,&h,sizeof(h));headers_={};
        if(!tail_.empty())queue(3,tail_.data(),tail_.size(),false);
    }
    void stop(){release();}
};

} // namespace skate3::viewer
