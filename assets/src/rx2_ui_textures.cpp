#include "skate3/assets/rx2_ui_textures.hpp"
#include "skate3/assets/rx2_world.hpp"
#include <algorithm>
#include <bit>
#include <array>
#include <limits>
#include <stdexcept>

namespace skate3::assets {
namespace {
std::size_t tiled_offset(std::uint32_t x,std::uint32_t y,std::uint32_t width,std::uint32_t bpp) {
    // XGAddress2DTiledOffset in bytes; `bpp` = bytes per element (texel or DXT block).
    if(bpp!=2&&bpp!=4&&bpp!=8&&bpp!=16) throw std::runtime_error("RX2 UI: unsupported tiled block size");
    const std::uint32_t aw=(width+31u)&~31u, log=static_cast<std::uint32_t>(std::countr_zero(bpp));
    const std::uint32_t group=((x>>5)+(y>>5)*(aw>>5))<<(log+7);
    const std::uint32_t intra=((x&7u)+((y&6u)<<2))<<log;
    const std::uint32_t tiled=group+((intra&~0x0fu)<<1)+(intra&0x0fu)+((y&8u)<<(3+log))+((y&1u)<<4);
    const std::uint32_t bank=((((y&8u)>>2)+(x>>3))&3u)<<6;
    return ((tiled&~0x1ffu)<<3)+((tiled&0x1c0u)<<2)+(tiled&0x3fu)+((y&16u)<<7)+bank;
}
std::uint8_t expand5(unsigned x){return static_cast<std::uint8_t>((x<<3)|(x>>2));}
std::uint8_t expand6(unsigned x){return static_cast<std::uint8_t>((x<<2)|(x>>4));}
void decode_block(const std::uint8_t* b,SkateTexture& out,std::uint32_t bx,std::uint32_t by) {
    std::uint8_t alpha[8]{b[0],b[1]};
    if(alpha[0]>alpha[1]) for(unsigned i=1;i<=6;i++) alpha[i+1]=static_cast<std::uint8_t>(((7-i)*alpha[0]+i*alpha[1])/7);
    else { for(unsigned i=1;i<=4;i++) alpha[i+1]=static_cast<std::uint8_t>(((5-i)*alpha[0]+i*alpha[1])/5); alpha[6]=0; alpha[7]=255; }
    std::uint64_t am=0; for(unsigned i=0;i<6;i++) am|=std::uint64_t(b[2+i])<<(8*i);
    const unsigned c0=b[8]|(unsigned(b[9])<<8), c1=b[10]|(unsigned(b[11])<<8);
    std::array<std::array<std::uint8_t,3>,4> c{};
    auto colour=[&](unsigned v){return std::array<std::uint8_t,3>{expand5((v>>11)&31),expand6((v>>5)&63),expand5(v&31)};};
    c[0]=colour(c0); c[1]=colour(c1);
    for(unsigned k=0;k<3;k++){c[2][k]=static_cast<std::uint8_t>((2*c[0][k]+c[1][k])/3);c[3][k]=static_cast<std::uint8_t>((c[0][k]+2*c[1][k])/3);}
    const std::uint32_t cm=std::uint32_t(b[12])|(std::uint32_t(b[13])<<8)|(std::uint32_t(b[14])<<16)|(std::uint32_t(b[15])<<24);
    for(unsigned py=0;py<4;py++) for(unsigned px=0;px<4;px++) {
        const auto x=bx*4+px,y=by*4+py; if(x>=out.width||y>=out.height) continue;
        const unsigned i=py*4+px, ai=static_cast<unsigned>((am>>(3*i))&7), ci=(cm>>(2*i))&3;
        auto* dst=out.rgba.data()+(std::size_t(y)*out.width+x)*4;
        dst[0]=c[ci][0]; dst[1]=c[ci][1]; dst[2]=c[ci][2]; dst[3]=alpha[ai];
    }
}
}
std::vector<SkateTexture> decode_rx2_ui_textures(std::span<const std::uint8_t> bytes,std::string source_name,std::string_view only) {
    const auto arena=parse_rx2(bytes,std::move(source_name));
    std::vector<SkateTexture> out; out.reserve(arena.textures.size());
    for(const auto& src:arena.textures) {
        if(!only.empty()&&src.name!=only) continue;
        if(src.format!=20) throw std::runtime_error("RX2 UI: expected retail DXT5 texture format 20: "+src.name);
        if(!src.width||!src.height||src.width>8192||src.height>8192) throw std::runtime_error("RX2 UI: invalid dimensions: "+src.name);
        const std::uint32_t bw=(src.width+3)/4,bh=(src.height+3)/4;
        // Row pitch comes from the fetch constant (dword 0 bits 22..30, in 32-texel units): untiled
        // UI surfaces are padded to 128 texels, so a 64x64 icon payload is 8192 bytes, not 4096.
        const std::uint32_t pitch_texels=((src.fetch[0]>>22)&0x1ffu)*32u;
        const std::uint32_t pitch=std::max(bw,pitch_texels/4u);
        const std::size_t block_count=std::size_t(bw)*bh;
        if(block_count>std::numeric_limits<std::size_t>::max()/16) throw std::runtime_error("RX2 UI: dimensions overflow");
        std::vector<std::uint8_t> linear(block_count*16);
        if(src.data_offset>bytes.size() || src.data_size>bytes.size()-static_cast<std::size_t>(src.data_offset)) throw std::runtime_error("RX2 UI: texture payload outside RX2: "+src.name);
        const auto payload=bytes.subspan(static_cast<std::size_t>(src.data_offset),src.data_size);
        for(std::uint32_t y=0;y<bh;y++) for(std::uint32_t x=0;x<bw;x++) {
            const auto off=src.tiled?tiled_offset(x,y,bw,16):(std::size_t(y)*pitch+x)*16;
            if(off+16>payload.size()) throw std::runtime_error("RX2 UI: top mip truncated: "+src.name);
            auto* d=linear.data()+(std::size_t(y)*bw+x)*16; std::copy_n(payload.data()+off,16,d);
            if(src.endian==1) for(unsigned k=0;k<16;k+=2) std::swap(d[k],d[k+1]);
            else if(src.endian==2) for(unsigned k=0;k<16;k+=4) std::reverse(d+k,d+k+4);
            else if(src.endian==3) for(unsigned k=0;k<16;k+=4){std::swap(d[k],d[k+2]);std::swap(d[k+1],d[k+3]);}
        }
        SkateTexture t; t.name=src.name; t.width=src.width; t.height=src.height;
        t.rgba.resize(std::size_t(t.width)*t.height*4);
        for(std::uint32_t y=0;y<bh;y++) for(std::uint32_t x=0;x<bw;x++) decode_block(linear.data()+(std::size_t(y)*bw+x)*16,t,x,y);
        out.push_back(std::move(t));
    }
    return out;
}
std::optional<SkateTexture> decode_rx2_rgb565_texture(std::span<const std::uint8_t> bytes,std::string_view name) {
    const auto arena=parse_rx2(bytes,std::string(name));
    for(const auto& src:arena.textures) {
        if(src.name!=name) continue;
        if(src.format!=4) throw std::runtime_error("RX2: expected Xenos k_5_6_5 texture: "+src.name);
        if(!src.width||!src.height||src.width>8192||src.height>8192) throw std::runtime_error("RX2: invalid dimensions: "+src.name);
        const std::uint32_t pitch=std::max(src.width,((src.fetch[0]>>22)&0x1ffu)*32u);
        if(src.data_offset>bytes.size() || src.data_size>bytes.size()-static_cast<std::size_t>(src.data_offset)) throw std::runtime_error("RX2: texture payload outside RX2: "+src.name);
        const auto payload=bytes.subspan(static_cast<std::size_t>(src.data_offset),src.data_size);
        SkateTexture t; t.name=src.name; t.width=src.width; t.height=src.height;
        t.rgba.resize(std::size_t(t.width)*t.height*4);
        for(std::uint32_t y=0;y<t.height;y++) for(std::uint32_t x=0;x<t.width;x++) {
            const auto off=src.tiled?tiled_offset(x,y,src.width,2):(std::size_t(y)*pitch+x)*2;
            if(off+2>payload.size()) throw std::runtime_error("RX2: top mip truncated: "+src.name);
            std::uint8_t b0=payload[off],b1=payload[off+1];
            if(src.endian==1) std::swap(b0,b1); // 8in16, then little-endian as in the DXT path
            const unsigned v=b0|(unsigned(b1)<<8);
            auto* d=t.rgba.data()+(std::size_t(y)*t.width+x)*4;
            d[0]=expand5((v>>11)&31); d[1]=expand6((v>>5)&63); d[2]=expand5(v&31); d[3]=255;
        }
        return t;
    }
    return std::nullopt;
}
std::optional<SkateTexture> decode_rx2_texture(std::span<const std::uint8_t> bytes,std::string_view name) {
    const auto arena=parse_rx2(bytes,std::string(name));
    for(const auto& src:arena.textures) {
        if(src.name!=name) continue;
        if(src.format==4) return decode_rx2_rgb565_texture(bytes,name);
        if(src.format==20) {
            return std::move(decode_rx2_ui_textures(bytes,std::string(name),name).front());
        }
        if(src.format!=6) throw std::runtime_error("RX2: unsupported texture format "+std::to_string(src.format)+": "+src.name);
        if(!src.width||!src.height||src.width>8192||src.height>8192) throw std::runtime_error("RX2: invalid dimensions: "+src.name);
        const std::uint32_t pitch=std::max(src.width,((src.fetch[0]>>22)&0x1ffu)*32u);
        if(src.data_offset>bytes.size() || src.data_size>bytes.size()-static_cast<std::size_t>(src.data_offset)) throw std::runtime_error("RX2: texture payload outside RX2: "+src.name);
        const auto payload=bytes.subspan(static_cast<std::size_t>(src.data_offset),src.data_size);
        SkateTexture t; t.name=src.name; t.width=src.width; t.height=src.height;
        t.rgba.resize(std::size_t(t.width)*t.height*4);
        for(std::uint32_t y=0;y<t.height;y++) for(std::uint32_t x=0;x<t.width;x++) {
            const auto off=src.tiled?tiled_offset(x,y,src.width,4):(std::size_t(y)*pitch+x)*4;
            if(off+4>payload.size()) throw std::runtime_error("RX2: top mip truncated: "+src.name);
            std::uint8_t b[4]{payload[off],payload[off+1],payload[off+2],payload[off+3]};
            if(src.endian==1){std::swap(b[0],b[1]);std::swap(b[2],b[3]);}
            else if(src.endian==3){std::swap(b[0],b[2]);std::swap(b[1],b[3]);}
            else if(src.endian==0) std::reverse(b,b+4); // the word is little-endian after no swap: make it big-endian ARGB
            // b now holds the 32-bit word big-endian: A R G B
            auto* d=t.rgba.data()+(std::size_t(y)*t.width+x)*4;
            d[0]=b[1]; d[1]=b[2]; d[2]=b[3]; d[3]=b[0];
        }
        return t;
    }
    return std::nullopt;
}
} // namespace skate3::assets
