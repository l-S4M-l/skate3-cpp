#include "skate3/animation_pose.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/hook_drive.hpp"
#include "feature_vmx.hpp"
#include <fstream>
#include <sstream>
#include <cmath>
#include <limits>
namespace skate3::research {
namespace {
std::uint32_t word(std::istream& in) {
    std::string text;if(!(in>>text)||text.size()!=8||text.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)
        throw std::runtime_error("Invalid pose word");
    auto w=static_cast<std::uint32_t>(std::stoul(text,nullptr,16));
    if(!std::isfinite(vmx::f(w)))throw std::runtime_error("Non-finite pose word");return w;
}
void end(std::istream& in){std::string extra;if(in>>extra)throw std::runtime_error("Trailing pose fields");}
}
AnimationPoseLibrary AnimationPoseLibrary::read(const std::filesystem::path& path) {
    skate3::io::ifstream in(path);std::string line;
    if(!std::getline(in,line)||(line!="S3POSE02"&&line!="S3POSE03"))throw std::runtime_error("Pose export requires bind-composed S3POSE02/03");
    const bool with_parts=line=="S3POSE03";
    if(!std::getline(in,line)||line!="REFERENCE RIG_TPOSE")throw std::runtime_error("Missing RIG_TPOSE composition provenance");
    AnimationPoseLibrary out;
    if(!std::getline(in,line))throw std::runtime_error("Missing pose source identity");
    {std::istringstream row(line);std::string tag;row>>tag>>out.source_sha256;end(row);
        if(tag!="SOURCE"||out.source_sha256.size()!=64||out.source_sha256.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)
            throw std::runtime_error("Invalid pose source identity");}
    AnimationPoseClip* current=nullptr;std::size_t remaining=0;
    while(std::getline(in,line)) {
        if(line.size()>8192)throw std::runtime_error("Oversized pose record");
        std::istringstream row(line);std::string tag;row>>tag;
        if(tag=="CLIP") {
            if(remaining)throw std::runtime_error("Truncated pose clip");
            std::string name;std::size_t count{};row>>name;const auto fps=vmx::f(word(row));
            if(!(row>>count))throw std::runtime_error("Missing pose frame count");end(row);
            if(name.empty()||!(fps>0.f)||count==0||count>65536||out.clips.size()>=256)throw std::runtime_error("Invalid pose clip");
            auto [it,inserted]=out.clips.emplace(name,AnimationPoseClip{fps,{}});
            if(!inserted)throw std::runtime_error("Duplicate pose clip");
            current=&it->second;current->frames.reserve(count);remaining=count;
        } else if(tag=="FRAME") {
            if(!current||!remaining)throw std::runtime_error("Unexpected pose frame");
            AnimationPoseFrame frame;for(unsigned i=0;i<3;++i)frame.com[i]=word(row);
            for(unsigned c=0;c<4;++c)for(unsigned i=0;i<3;++i)frame.board[c][i]=word(row);
            end(row);
            if(with_parts){
                if(!std::getline(in,line))throw std::runtime_error("Missing pose parts");
                std::istringstream parts(line);std::string part_tag;parts>>part_tag;if(part_tag!="PARTS")throw std::runtime_error("Expected pose parts");
                auto& p=frame.parts.emplace();for(auto& m:p)for(auto& w:m)w=word(parts);end(parts);
            }
            current->frames.push_back(frame);--remaining;
        } else throw std::runtime_error("Unknown pose record");
    }
    if(remaining||out.clips.empty())throw std::runtime_error("Incomplete pose library");
    return out;
}
const AnimationPoseFrame& AnimationPoseLibrary::key(const std::string& name,float time)const {
    if(!std::isfinite(time)||time<0.f)throw std::invalid_argument("Invalid animation sample time");
    const auto& clip=clips.at(name);if(clip.frames.empty()||!(clip.fps>0.f))throw std::invalid_argument("Empty pose clip");
    const float frame=std::floor(time*clip.fps);
    const auto index=frame>=static_cast<float>(clip.frames.size()-1)?clip.frames.size()-1:static_cast<std::size_t>(frame);
    return clip.frames[index];
}
AnimationPoseFrame animation_pose_to_world(const AnimationPoseFrame& local,const BoardPose& carrier,QueryOps backend) {
    const vmx::Ops op{backend.feature};
    const auto map=[&](VectorWords v,bool point) {
        const auto first=point?op.vmadd(carrier[0],vmx::splat(v[0]),carrier[3]):op.scaled(carrier[0],v[0]);
        return op.vmadd(carrier[2],vmx::splat(v[2]),op.vmadd(carrier[1],vmx::splat(v[1]),first));
    };
    AnimationPoseFrame out;out.com=map(local.com,true);
    for(unsigned c=0;c<4;++c)out.board[c]=map(local.board[c],c==3);return out;
}
VectorWords animation_board_quaternion(const BoardPose& board,JointBuildOps backend) {
#if defined(SKATE3_HAS_HOOK_DRIVE)
    std::array<std::uint32_t,12> basis;for(unsigned c=0;c<3;++c)for(unsigned r=0;r<4;++r)basis[c*4+r]=board[c][r];
    HookDrive temp;set_hook_child_frame(temp,basis,backend);return {temp.frames[0],temp.frames[1],temp.frames[2],temp.frames[3]};
#else
    (void)board;(void)backend;throw std::runtime_error("Pose quaternion requires private hook transcription");
#endif
}
}
