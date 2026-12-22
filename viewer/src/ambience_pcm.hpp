// Native bed graph: SnP1 -> Rch0 -> Rsp0 -> Gai0 -> LI20 -> Sen0.
// TU3-derived reference graph and channel routing; GNU GPL v3 reference license
// is preserved in docs/licenses/skate-audio-reference-GPL-3.0.txt.
// Host gain/send ramps and shared bus effects remain unported.
#pragma once
#include "aems_iir2.hpp"
#include "eaac_decode.hpp"
#include "skate3/io/long_path.hpp"
#include <memory>
#include <array>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>
namespace skate3::viewer::audio {
inline constexpr std::size_t kAmbienceFrames=256, kAmbienceSamples=256*6;
struct AmbiencePcm {
    std::vector<std::int16_t> data;
    std::uint32_t loop_start{};
    bool looped{};
    std::size_t frames() const {return data.size()/5;}
    static AmbiencePcm load(const std::filesystem::path& path) {
        skate3::io::ifstream f(path,std::ios::binary);
        if(!f) throw std::runtime_error("Missing ambience WAV: "+path.string());
        std::vector<std::uint8_t> bytes=skate3::io::read_rest(f);
        auto le=[&](std::size_t at,std::size_t n) {
            if(at>bytes.size() || n>bytes.size()-at) throw std::runtime_error("Truncated ambience WAV");
            std::uint32_t v=0;for(std::size_t i=0;i<n;++i)v|=std::uint32_t(bytes[at+i])<<(i*8);return v;
        };
        if(bytes.size()<12 || le(0,4)!=0x46464952u || le(8,4)!=0x45564157u) throw std::runtime_error("Invalid ambience RIFF");
        bool format=false;std::size_t data_at=0,data_size=0;
        for(std::size_t at=12;at+8<=bytes.size();) {
            const auto tag=le(at,4), n=le(at+4,4);const auto body=at+8;
            if(n>bytes.size()-body) throw std::runtime_error("Ambience chunk exceeds WAV");
            if(tag==0x20746d66u) {
                if(n<16 || le(body,2)!=1 || le(body+2,2)!=5 || le(body+4,4)!=48000 || le(body+14,2)!=16)
                    throw std::runtime_error("Ambience requires native PCM16 5ch 48kHz");
                format=true;
            } else if(tag==0x61746164u) {data_at=body;data_size=n;}
            at=body+n+(n&1u);
        }
        if(!format || data_size==0 || data_size%10!=0) throw std::runtime_error("Invalid ambience PCM data");
        AmbiencePcm pcm;pcm.data.reserve(data_size/2);
        for(std::size_t at=data_at;at<data_at+data_size;at+=2)
            pcm.data.push_back(std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(le(at,2))));
        auto metadata=path;metadata.replace_extension(".s3loop");
        skate3::io::ifstream loop(metadata,std::ios::binary);
        if(!loop) throw std::runtime_error("Missing ambience loop metadata: "+metadata.string());
        bytes=skate3::io::read_rest(loop);
        if(bytes.size()!=20 || le(0,4)!=0x4c413353u || le(4,4)!=0x31303050u)
            throw std::runtime_error("Invalid ambience loop metadata");
        pcm.loop_start=le(8,4);pcm.looped=le(16,4)!=0;
        if(le(12,4)!=pcm.frames() || pcm.loop_start>=pcm.frames()) throw std::runtime_error("Ambience loop/header mismatch");
        return pcm;
    }
    // ==== retail direct ==== a bed decoded from the retail ambienceresident.big .snr / ambience.big .sns pair (eaac_decode.hpp): the
    // same native 5-channel 48 kHz PCM, loop start and loop flag the converted WAV / .s3loop carried.
    static AmbiencePcm from_eaac(EaacPcm eaac) {
        if(eaac.channels!=5 || eaac.rate!=48000 || eaac.frames==0) throw std::runtime_error("Ambience requires native 5ch 48kHz");
        AmbiencePcm pcm;pcm.data=std::move(eaac.interleaved);pcm.loop_start=eaac.loop_start;pcm.looped=eaac.looped;
        if(pcm.loop_start>=pcm.frames()) pcm.loop_start=0;
        return pcm;
    }
};
class AmbiencePcmVoice {
    std::shared_ptr<const AmbiencePcm> shared_; // ==== retail direct ==== a decoded bed may be kept for the next visit
    const AmbiencePcm& pcm_;
    std::uint64_t position_{};
    std::uint32_t fraction_{};
    std::array<skate3::viewer::AemsIir2,5> filters_;
    float sample(std::uint64_t frame,std::size_t channel) const {
        const auto count=pcm_.frames();
        if(frame>=count) {
            if(!pcm_.looped) return 0.f;
            frame=pcm_.loop_start+(frame-pcm_.loop_start)%(count-pcm_.loop_start);
        }
        return static_cast<float>(pcm_.data[static_cast<std::size_t>(frame)*5+channel])*(1.f/32768.f);
    }
public:
    explicit AmbiencePcmVoice(AmbiencePcm pcm):AmbiencePcmVoice(std::make_shared<const AmbiencePcm>(std::move(pcm))) {}
    explicit AmbiencePcmVoice(std::shared_ptr<const AmbiencePcm> pcm):shared_(std::move(pcm)),pcm_(*shared_) {
        if(pcm_.frames()==0 || pcm_.loop_start>=pcm_.frames()) throw std::runtime_error("Empty/invalid ambience voice");
    }
    void render(std::array<float,kAmbienceSamples>& out,float pitch,float gain,float lpf_hz,float user_gain) {
        const float scaled=pitch*65536.f;
        const auto step=std::isnan(scaled)||scaled<=0.f?0u:
            static_cast<std::uint32_t>(std::min(262144.0,static_cast<double>(scaled)+.5));
        for(auto& filter:filters_) filter.prepare(lpf_hz);
        constexpr std::array<std::size_t,5> route{0,2,1,4,5};
        for(std::size_t i=0;i<kAmbienceFrames;++i) {
            const float weight=static_cast<float>(fraction_)*std::bit_cast<float>(0x377FFC9Cu);
            for(std::size_t c=0;c<5;++c) {
                const float a=sample(position_,c), b=sample(position_+1,c);
                const float value=std::fma(b-a,weight,a)*gain;
                out[i*6+route[c]]+=filters_[c].process(value,i)*user_gain;
            }
            const auto total=fraction_+step; position_+=total>>16;fraction_=total&65535u;
            if(pcm_.looped && position_>=pcm_.frames())
                position_=pcm_.loop_start+(position_-pcm_.loop_start)%(pcm_.frames()-pcm_.loop_start);
        }
    }
};
}
