// Host playback adapter for original EA VP6 movies. No authored timings/art.
// EA-XA block decoding adapted from skate2-formats ea_xa.rs (MIT),
// checked against the Skate 3 movie's GSTR/SDEN data. Video uses installed FFmpeg.
/*
EA-XA adaptation notice:
MIT License

Copyright (c) 2026 skate6743 and contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/
#pragma once
#include "skate3/assets/skate_map.hpp"
#include "audio_device.hpp"
#include <windows.h>
#include <mmreg.h>
#include <mmsystem.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <vector>
namespace skate3::viewer {
class StartupMovie {
    HANDLE output_=nullptr,process_=nullptr;
    HWAVEOUT audio_=nullptr; WAVEHDR wave_{}; bool prepared_=false;
    std::vector<std::int16_t> pcm_;
    std::uint32_t width_{},height_{},count_{},num_{},den_{},rate_{},channels_{};
    std::uint32_t decoded_=0; bool started_=false;
    struct History { float a=0,b=0; };
    static std::uint32_t be(const std::vector<std::uint8_t>& b,std::size_t at,unsigned n=4){
        if(at+n>b.size())throw std::runtime_error("Truncated original movie audio");
        std::uint32_t v=0;for(unsigned i=0;i<n;++i)v=(v<<8)|b[at+i];return v;
    }
    static std::uint32_t le(const std::vector<std::uint8_t>& b,std::size_t at,unsigned n=4){
        if(at+n>b.size())throw std::runtime_error("Truncated original movie header");
        std::uint32_t v=0;for(unsigned i=0;i<n;++i)v|=std::uint32_t(b[at+i])<<(8*i);return v;
    }
    static void decode_audio(const std::vector<std::uint8_t>& b,std::size_t begin,std::size_t end,std::vector<History>& history,std::vector<std::int16_t>& pcm,float volume){
        constexpr float filter[2][4]={{0,.9375f,1.796875f,1.53125f},{0,0,-.8125f,-.859375f}};
        const auto samples=be(b,begin);const auto channels=history.size();const auto data=begin+4*(channels+1);
        if(samples>65536||data>end)throw std::runtime_error("Invalid original EA-XA block");
        std::vector<std::vector<float>> decoded(channels);
        for(std::size_t c=0;c<channels;++c){
            auto at=data+be(b,begin+4*(c+1));auto& out=decoded[c];float a=history[c].a,h=history[c].b;
            while(out.size()<samples){
                if(at>=end)throw std::runtime_error("Truncated EA-XA frame");
                const auto head=b[at];const auto bytes=head==0xee?61u:15u;if(bytes>end-at)throw std::runtime_error("Truncated EA-XA frame");
                if(head==0xee){
                    for(unsigned i=0;i<28;++i)out.push_back(static_cast<float>(static_cast<std::int16_t>(be(b,at+5+2*i,2))));
                    h=out[out.size()-2];a=out.back();
                }else{
                    const auto shift=head&15;const auto k=(head>>4)&3;
                    for(unsigned j=1;j<15;++j)for(unsigned n:{unsigned(b[at+j]>>4),unsigned(b[at+j]&15)}){
                        const int signed_n=n<8?static_cast<int>(n):static_cast<int>(n)-16;
                        const float residual=shift>12?0.f:static_cast<float>((signed_n*4096)>>shift);
                        const float sample=std::fma(a,filter[0][k],std::fma(h,filter[1][k],residual));h=a;a=sample;out.push_back(sample);
                    }
                }
                at+=bytes;
            }
            history[c]={a,h};
        }
        for(std::size_t i=0;i<samples;++i)for(std::size_t c=0;c<channels;++c){
            // Native decoder truncates to i32 then stores low 16 bits. Host gain
            // is applied afterwards, matching the asset's recovered .8 volume.
            const auto sample=static_cast<std::int16_t>(static_cast<std::int32_t>(decoded[c][i]));
            pcm.push_back(static_cast<std::int16_t>(static_cast<float>(sample)*volume));
        }
    }
public:
    assets::SkateTexture frame;
    StartupMovie(const StartupMovie&)=delete;StartupMovie& operator=(const StartupMovie&)=delete;
    StartupMovie(const std::filesystem::path& path,bool mute,float volume){try{
        // chunk by chunk: the pictures (most of a 650 MB film) are FFmpeg's to read
        std::ifstream file(path,std::ios::binary|std::ios::ate);if(!file)throw std::runtime_error("Missing original EA/Black Box movie: "+path.string());
        auto left=static_cast<std::uint64_t>(file.tellg());file.seekg(0);
        channels_=1;rate_=48000;std::uint32_t codec=10;std::vector<History> history;unsigned video_chunks=0;std::vector<std::uint8_t> bytes;
        while(left){
            if(left<8)throw std::runtime_error("Truncated EA chunk header");
            bytes.resize(8);file.read(reinterpret_cast<char*>(bytes.data()),8);
            const std::string tag(bytes.begin(),bytes.begin()+4);const std::uint64_t size=le(bytes,4);
            if(!width_&&tag!="MVhd")throw std::runtime_error("Expected original EA MVhd movie");
            if(size<8||size>left)throw std::runtime_error("Invalid EA chunk size");left-=size;
            if(tag=="MV0K"||tag=="MV0F")++video_chunks;
            if(tag!="MVhd"&&tag!="SHEN"&&(tag!="SDEN"||mute)){file.seekg(static_cast<std::streamoff>(size-8),std::ios::cur);continue;}
            bytes.resize(static_cast<std::size_t>(size));file.read(reinterpret_cast<char*>(bytes.data())+8,static_cast<std::streamsize>(size-8));
            if(!file)throw std::runtime_error("Truncated original EA movie");
            if(tag=="MVhd"){
                width_=le(bytes,12,2);height_=le(bytes,14,2);count_=le(bytes,16);num_=le(bytes,24);den_=le(bytes,28,2);
                if(!width_||!height_||width_>8192||height_>8192||!count_||!num_||!den_)throw std::runtime_error("Invalid original EA movie dimensions/rate");
            }else if(tag=="SHEN"){
                for(std::size_t p=16;p<bytes.size();){const auto t=bytes[p++];if(t==0xfc||t==0xfd)continue;if(t==0xff||t==0xfe)break;if(p>=bytes.size())throw std::runtime_error("Truncated GSTR tag");
                    std::size_t n=bytes[p++];if(n==255){n=be(bytes,p);p+=4;}if(n>bytes.size()-p)throw std::runtime_error("Invalid GSTR tag size");const auto v=n<=4?be(bytes,p,static_cast<unsigned>(n)):0;p+=n;
                    if(t==0x82)channels_=v;else if(t==0x84)rate_=v;else if(t==0xa0)codec=v;
                }
                if(codec!=10||!channels_||channels_>8||!rate_)throw std::runtime_error("Unsupported original EA movie audio format");history.resize(channels_);
                if(!mute)pcm_.reserve(static_cast<std::size_t>((duration()+1.)*rate_)*channels_);
            }else{if(history.empty())throw std::runtime_error("EA audio block before English header");decode_audio(bytes,8,bytes.size(),history,pcm_,volume);}
        }
        if(!count_||video_chunks!=count_)throw std::runtime_error("EA movie frame count disagrees with MVhd");
        static std::mutex starting;std::unique_lock one_at_a_time(starting); // another film's FFmpeg must not inherit this one's pipe
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};HANDLE write=nullptr;
        if(!CreatePipe(&output_,&write,&sa,0))throw std::runtime_error("Cannot create FFmpeg video pipe");
        SetHandleInformation(output_,HANDLE_FLAG_INHERIT,0);
        auto command=std::wstring(L"ffmpeg.exe -nostdin -v error -i \"")+path.wstring()+L"\" -map 0:v:0 -an -fps_mode passthrough -f rawvideo -pix_fmt rgba pipe:1";
        wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);const auto log_path=std::filesystem::path(temp)/(L"skate3-startup-ffmpeg-"+std::to_wstring(GetCurrentProcessId())+L".log");
        HANDLE log=CreateFileW(log_path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;si.hStdOutput=write;si.hStdError=log==INVALID_HANDLE_VALUE?GetStdHandle(STD_ERROR_HANDLE):log;si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);PROCESS_INFORMATION pi{};
        const auto ok=CreateProcessW(nullptr,command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi);CloseHandle(write);if(log!=INVALID_HANDLE_VALUE)CloseHandle(log);one_at_a_time.unlock();
        if(!ok)throw std::runtime_error("FFmpeg is required on PATH to decode the original VP6 movie");process_=pi.hProcess;CloseHandle(pi.hThread);
        frame.name="original EA/Black Box movie";frame.width=width_;frame.height=height_;frame.rgba.resize(std::size_t(width_)*height_*4);read_frame();
        if(!mute&&!pcm_.empty()){
            WAVEFORMATEXTENSIBLE format{};format.Format.wFormatTag=WAVE_FORMAT_EXTENSIBLE;format.Format.nChannels=static_cast<WORD>(channels_);format.Format.nSamplesPerSec=rate_;format.Format.wBitsPerSample=16;
            format.Format.nBlockAlign=static_cast<WORD>(channels_*2);format.Format.nAvgBytesPerSec=rate_*channels_*2;format.Format.cbSize=22;format.Samples.wValidBitsPerSample=16;
            format.dwChannelMask=channels_==6?0x3fu:channels_==2?3u:channels_==1?4u:0u;format.SubFormat={1,0,0x0010,{0x80,0,0,0xaa,0,0x38,0x9b,0x71}};
            if(s3_waveOutOpen(&audio_,WAVE_MAPPER,&format.Format,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR)throw std::runtime_error("Cannot open movie audio output (use --mute for diagnostics)");
            wave_.lpData=reinterpret_cast<LPSTR>(pcm_.data());wave_.dwBufferLength=static_cast<DWORD>(pcm_.size()*2);
            if(s3_waveOutPrepareHeader(audio_,&wave_,sizeof(wave_))!=MMSYSERR_NOERROR)throw std::runtime_error("Cannot prepare movie audio");prepared_=true;
        }
    }catch(...){close();throw;}}
    ~StartupMovie(){close();}
    void close(){if(audio_){s3_waveOutReset(audio_);if(prepared_)s3_waveOutUnprepareHeader(audio_,&wave_,sizeof(wave_));s3_waveOutClose(audio_);audio_=nullptr;}if(output_){CloseHandle(output_);output_=nullptr;}if(process_){if(WaitForSingleObject(process_,1000)==WAIT_TIMEOUT)TerminateProcess(process_,1);CloseHandle(process_);process_=nullptr;}}
    void start(){if(started_)return;started_=true;if(audio_&&s3_waveOutWrite(audio_,&wave_,sizeof(wave_))!=MMSYSERR_NOERROR)throw std::runtime_error("Cannot play original movie audio");}
    double position(double host_seconds)const{if(audio_&&started_){MMTIME time{};time.wType=TIME_SAMPLES;if(s3_waveOutGetPosition(audio_,&time,sizeof(time))==MMSYSERR_NOERROR&&time.wType==TIME_SAMPLES)return (wave_.dwFlags&WHDR_DONE)?std::max(host_seconds,double(time.u.sample)/rate_):double(time.u.sample)/rate_;}return host_seconds;}
    double duration()const{return double(count_)*den_/num_;}
    unsigned frame_count()const{return count_;}
    unsigned decoded_frames()const{return decoded_;}
    double audio_duration()const{return rate_&&channels_?double(pcm_.size())/rate_/channels_:0.;}
    bool advance(double seconds){const auto wanted=std::min(count_-1,static_cast<std::uint32_t>(std::max(0.,seconds)*num_/den_));bool changed=false;while(decoded_<=wanted){read_frame();changed=true;}return changed;}
private:
    void read_frame(){std::size_t at=0;while(at<frame.rgba.size()){DWORD got=0;if(!ReadFile(output_,frame.rgba.data()+at,static_cast<DWORD>(frame.rgba.size()-at),&got,nullptr)||!got)throw std::runtime_error("FFmpeg ended before original movie frame "+std::to_string(decoded_));at+=got;}++decoded_;}
};
} // namespace skate3::viewer
