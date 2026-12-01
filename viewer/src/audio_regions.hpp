// Region lookup adapted from Skate 3 Rust game_audio/library.rs, GNU GPL v3.
// See docs/licenses/skate-audio-reference-GPL-3.0.txt.
// RECOVERED region_layers box/node format; ordered first nonempty tile and child ties.
#pragma once
#include <array>
#include "skate3/io/long_path.hpp"
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>
#include <utility>
namespace skate3::viewer::audio {
struct AudioRegionTile {
    std::array<float,4> box{};
    std::vector<std::array<std::uint16_t,5>> nodes;
    std::vector<std::uint64_t> keys;
    std::optional<std::uint64_t> key(float x,float z) const {
        auto [cx,cz,hx,hz]=box;
        if(nodes.empty() || std::abs(x-cx)>hx || std::abs(z-cz)>hz) return {};
        std::size_t index=0;
        for(unsigned depth=0;depth<64;++depth) {
            if(index>=nodes.size()) return {};
            const auto& node=nodes[index];
            if(node[0]==65535) {
                if(node[4]==65535 || node[4]>=keys.size()) return {};
                return keys[node[4]];
            }
            hx*=.5f; hz*=.5f;
            constexpr std::array<std::array<float,2>,4> signs{{{-1,-1},{-1,1},{1,-1},{1,1}}};
            bool found=false;
            for(std::size_t child=0;child<4;++child) {
                const auto [sx,sz]=signs[child];
                if(std::abs(x-(cx+sx*hx))<=hx && std::abs(z-(cz+sz*hz))<=hz) {
                    cx+=sx*hx; cz+=sz*hz; index=node[child]; found=true; break;
                }
            }
            if(!found) return {};
        }
        return {};
    }
};
class AudioRegions {
public:
    std::vector<AudioRegionTile> tiles;
    std::optional<std::uint64_t> key(float x,float z) const {
        for(const auto& tile:tiles) if(auto result=tile.key(x,z)) return result;
        return {};
    }
    static AudioRegions from_bytes(std::span<const std::uint8_t> bytes) {
        if(bytes.size()<12 || std::memcmp(bytes.data(),"S3ARGN01",8)!=0) throw std::runtime_error("Invalid audio region pack");
        std::size_t at=8;
        auto word=[&](std::size_t n)->std::uint64_t {
            if(n>bytes.size()-at) throw std::runtime_error("Truncated audio region pack");
            std::uint64_t v=0; for(std::size_t i=0;i<n;++i) v|=std::uint64_t(bytes[at++])<<(8*i);
            return v;
        };
        const auto count=word(4);
        if(count>(bytes.size()-at)/24) throw std::runtime_error("Invalid region tile count");
        AudioRegions result;
        for(std::uint64_t i=0;i<count;++i) {
            AudioRegionTile tile;
            for(auto& v:tile.box) v=std::bit_cast<float>(static_cast<std::uint32_t>(word(4)));
            for(float v:tile.box) if(!std::isfinite(v)) throw std::runtime_error("Nonfinite region box");
            if(tile.box[2]<0 || tile.box[3]<0) throw std::runtime_error("Negative region extent");
            const auto nodes=word(4), keys=word(4);
            if(nodes>(bytes.size()-at)/10) throw std::runtime_error("Invalid region node count");
            tile.nodes.resize(static_cast<std::size_t>(nodes));
            for(auto& node:tile.nodes) for(auto& v:node) v=static_cast<std::uint16_t>(word(2));
            if(keys>(bytes.size()-at)/8) throw std::runtime_error("Invalid region key count");
            for(std::uint64_t k=0;k<keys;++k) tile.keys.push_back(word(8));
            result.tiles.push_back(std::move(tile));
        }
        if(at!=bytes.size()) throw std::runtime_error("Trailing audio region data");
        return result;
    }
    static AudioRegions load(const std::filesystem::path& path) {
        skate3::io::ifstream f(path,std::ios::binary);
        if(!f) throw std::runtime_error("Missing audio region pack: "+path.string());
        std::vector<std::uint8_t> bytes=skate3::io::read_rest(f);
        return from_bytes(bytes);
    }
};
}
