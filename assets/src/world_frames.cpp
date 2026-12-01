#include "skate3/assets/world_frames.hpp"
#include "skate3/io/long_path.hpp"
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <set>
#include <stdexcept>
namespace skate3::assets {
std::uint64_t world_frame_fingerprint(const SkateMap& map){
    std::uint64_t h=14695981039346656037ull;
    auto mix=[&](auto values){for(auto byte:std::as_bytes(values))h=(h^std::to_integer<std::uint8_t>(byte))*1099511628211ull;};
    mix(std::span(map.geometry.vertices));mix(std::span(map.geometry.indices));return h;
}
std::size_t apply_world_frames(SkateMap& map,std::span<const std::uint8_t> data){
    auto fail=[](){throw std::runtime_error("world frames: invalid/mismatched sidecar");};
    if(data.size()<24||std::memcmp(data.data(),"S3FRAME2",8)!=0)fail();
    auto u32=[&](std::size_t p){return std::uint32_t(data[p])|std::uint32_t(data[p+1])<<8|std::uint32_t(data[p+2])<<16|std::uint32_t(data[p+3])<<24;};
    const auto count=u32(12);const auto expected=std::uint64_t(u32(16))|(std::uint64_t(u32(20))<<32);
    if(u32(8)!=map.geometry.vertices.size()||data.size()!=24+std::uint64_t(count)*20||expected!=world_frame_fingerprint(map))fail();
    std::set<std::uint32_t> seen;
    for(std::uint32_t i=0;i<count;++i){const auto off=24+std::size_t(i)*20;const auto id=u32(off);
        if(id>=map.geometry.vertices.size()||!seen.insert(id).second)fail();
        for(unsigned c=0;c<3;++c)if(!std::isfinite(std::bit_cast<float>(u32(off+4+c*4))))fail();
        if(data[off+19]!=127&&data[off+19]!=129)fail(); // signed +/-127 handedness
    }
    for(std::uint32_t i=0;i<count;++i){const auto off=24+std::size_t(i)*20;auto& v=map.geometry.vertices[u32(off)];
        for(unsigned c=0;c<3;++c)v.normal[c]=std::bit_cast<float>(u32(off+4+c*4));
        std::memcpy(v.tangent_frame,data.data()+off+16,4);
    }return count;
}
std::size_t load_world_frames(SkateMap& map,const std::filesystem::path& path){
    skate3::io::ifstream f(path,std::ios::binary|std::ios::ate);if(!f)throw std::runtime_error("world frames: cannot open sidecar");
    const auto size=f.tellg();if(size<0||size>std::streamoff(1ull<<30))throw std::runtime_error("world frames: invalid file size");
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));f.seekg(0);f.read(reinterpret_cast<char*>(data.data()),size);
    if(!f)throw std::runtime_error("world frames: truncated read");return apply_world_frames(map,data);
}
}
