#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/assets/native_unlock_save.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/memcard_save.hpp"
#include "skate3/assets/native_challenge_status_save.hpp"
#include <stdexcept>
#include <fstream>
#include <chrono>
#include <algorithm>

namespace skate3::assets {
namespace {
std::uint32_t read_word(std::span<const std::uint8_t> bytes,std::size_t offset){
    if(offset>bytes.size()||bytes.size()-offset<4)throw std::runtime_error("Native unlock chunk: truncated word");
    return (std::uint32_t(bytes[offset])<<24)|(std::uint32_t(bytes[offset+1])<<16)|(std::uint32_t(bytes[offset+2])<<8)|bytes[offset+3];
}
void append_word(std::vector<std::uint8_t>& bytes,std::uint32_t value){
    for(int shift=24;shift>=0;shift-=8)bytes.push_back(static_cast<std::uint8_t>(value>>shift));
}
void integer_tuple(std::vector<std::uint8_t>& bytes,std::uint32_t value){append_word(bytes,4);append_word(bytes,value);}
void store_word(std::vector<std::uint8_t>& bytes,std::size_t at,std::uint32_t value){
    for(unsigned i=0;i<4;++i)bytes.at(at+i)=static_cast<std::uint8_t>(value>>(24-8*i));
}
std::vector<std::uint8_t> read_component_bytes(const std::filesystem::path& path){
    skate3::io::ifstream file(path,std::ios::binary|std::ios::ate);
    if(!file)throw std::runtime_error("Native save: cannot open payload");
    const auto size=file.tellg();
    if(size<16||size>4*1024*1024)throw std::runtime_error("Native save: invalid payload length");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
    if(!file)throw std::runtime_error("Native save: payload read failed");
    return bytes;
}
std::size_t find_component_data(std::span<const std::uint8_t> bytes,std::size_t begin,std::size_t end,unsigned depth,std::uint32_t tag){
    if(depth>32)throw std::runtime_error("Native profile: excessive chunk nesting");
    for(auto at=begin;at<end;){
        if(end-at<16)throw std::runtime_error("Native profile: truncated chunk header");
        const auto length=read_word(bytes,at+8);
        const auto aligned=(std::size_t(length)+3)&~std::size_t(3);
        if(aligned>end-at-16)throw std::runtime_error("Native profile: chunk exceeds parent");
        if(read_word(bytes,at)==tag)return at;
        if(bytes[at+12]){
            const auto found=find_component_data(bytes,at+16,at+16+length,depth+1,tag);
            if(found!=bytes.size())return found;
        }
        at+=16+aligned;
    }
    return bytes.size();
}
std::size_t profile_component_offset(std::span<const std::uint8_t> bytes,std::uint32_t tag){
    if(bytes.size()!=0x280004||read_word(bytes,0)!=native_profile_crc(bytes.subspan(4)))
        throw std::runtime_error("Native profile: invalid raw SKATER.P size or CRC");
    if(read_word(bytes,20)!=0x59f2d89bu||!bytes[32])throw std::runtime_error("Native profile: MEMCARD_ROOT missing");
    const auto length=read_word(bytes,28);
    if(length>bytes.size()-36)throw std::runtime_error("Native profile: root exceeds payload");
    const auto offset=find_component_data(bytes,36,36+length,0,tag);
    if(offset==bytes.size())throw std::runtime_error("Native profile: requested component missing");
    return offset;
}

// ==== bug-scan ==== the shared crash-safe replace (flushes the temp file before the rename; memcard_save.cpp).
void atomic_save_bytes(const std::filesystem::path& path,std::span<const std::uint8_t> bytes){write_file_atomic(path,bytes);}

}
bool NativeUnlockChunk::contains(std::uint32_t category,std::uint32_t name_hash) const {
    if(active_count>capacity)throw std::runtime_error("Native unlock chunk: count exceeds native capacity");
    for(std::size_t i=0;i<active_count;++i)if(records[i].category==category&&records[i].name_hash==name_hash)return true;
    return false;
}
std::uint32_t native_unlock_name_hash(std::string_view name){
    std::uint32_t hash=0x811c9dc5u;
    for(unsigned char c:name){hash*=0x01000193u;hash^=c;}
    return hash;
}
bool NativeUnlockChunk::is_new(std::uint32_t category,std::uint32_t name_hash) const {
    if(active_count>capacity)throw std::runtime_error("Native unlock chunk: count exceeds native capacity");
    for(std::size_t i=0;i<active_count;++i)if(records[i].category==category&&records[i].name_hash==name_hash)return records[i].flag!=0;
    return false;
}
std::size_t NativeUnlockChunk::clear_new(std::uint32_t category){
    if(active_count>capacity)throw std::runtime_error("Native unlock chunk: count exceeds native capacity");
    std::size_t changed=0;
    for(std::size_t i=0;i<active_count;++i)if(records[i].category==category&&records[i].flag!=0){records[i].flag=0;++changed;}
    return changed;
}
bool NativeUnlockChunk::unlock(std::uint32_t category,std::uint32_t name_hash){
    if(category>=13||contains(category,name_hash))return false;
    if(active_count==capacity)throw std::runtime_error("Native unlock chunk: native capacity exhausted");
    records[active_count++]={category,name_hash,1}; //82503C30: persistent grant sets this byte.
    return true;
}
std::uint32_t native_profile_crc(std::span<const std::uint8_t> bytes){
    if(bytes.size()<4)return 0;
    static constexpr auto table=[](){std::array<std::uint32_t,256> result{};
        for(std::uint32_t i=0;i<256;++i){auto value=i<<24;for(int bit=0;bit<8;++bit)value=(value<<1)^((value&0x80000000u)?0x04c11db7u:0u);result[i]=value;}
        return result;}();
    auto crc=~read_word(bytes,0);
    for(auto byte:bytes.subspan(4))crc=table[crc>>24]^(crc<<8)^byte;
    const auto result=~crc;return result?result:0xffffffffu;
}
NativeChallengeStatusChunk decode_native_profile_challenge_status(std::span<const std::uint8_t> bytes){
    return decode_native_challenge_status_chunk(bytes.subspan(profile_component_offset(bytes,NativeChallengeStatusChunk::tag)));
}
NativeUnlockChunk decode_native_profile_unlocks(std::span<const std::uint8_t> bytes){
    return decode_native_unlock_chunk(bytes.subspan(profile_component_offset(bytes,NativeUnlockChunk::tag)));
}
std::vector<std::uint8_t> replace_native_profile_unlocks(std::span<const std::uint8_t> bytes,const NativeUnlockChunk& chunk){
    const auto offset=profile_component_offset(bytes,NativeUnlockChunk::tag);
    const auto replacement=encode_native_unlock_chunk(chunk);
    const auto length=read_word(bytes,offset+8);
    if(length!=read_word(replacement,8))throw std::runtime_error("Native profile: unsupported unlock component layout change");
    (void)decode_native_unlock_chunk(bytes.subspan(offset));
    std::vector<std::uint8_t> result(bytes.begin(),bytes.end());
    std::copy_n(replacement.begin(),length,result.begin()+static_cast<std::ptrdiff_t>(offset));
    store_word(result,0,native_profile_crc(std::span<const std::uint8_t>(result).subspan(4)));
    return result;
}
std::vector<std::uint8_t> replace_native_profile_challenge_status(std::span<const std::uint8_t> bytes,const NativeChallengeStatusChunk& chunk){
    const auto offset=profile_component_offset(bytes,NativeChallengeStatusChunk::tag);
    (void)decode_native_challenge_status_chunk(bytes.subspan(offset));
    const auto replacement=encode_native_challenge_status_chunk(chunk);
    const auto length=read_word(bytes,offset+8);
    if(length!=read_word(replacement,8))throw std::runtime_error("Native profile: unsupported challenge component layout change");
    std::vector<std::uint8_t> result(bytes.begin(),bytes.end());
    std::copy_n(replacement.begin(),length,result.begin()+static_cast<std::ptrdiff_t>(offset));
    store_word(result,0,native_profile_crc(std::span<const std::uint8_t>(result).subspan(4)));return result;
}
NativeChallengeStatusChunk read_native_challenge_status_chunk(const std::filesystem::path& path){
    const auto bytes=read_component_bytes(path);
    return bytes.size()==0x280004?decode_native_profile_challenge_status(bytes):decode_native_challenge_status_chunk(bytes);
}
void write_native_challenge_status_chunk(const std::filesystem::path& path,const NativeChallengeStatusChunk& chunk){
    auto bytes=encode_native_challenge_status_chunk(chunk);
    if(skate3::io::exists(path)){
        const auto original=read_component_bytes(path);
        if(original.size()==0x280004)bytes=replace_native_profile_challenge_status(original,chunk);
        else (void)decode_native_challenge_status_chunk(original);
    }
    atomic_save_bytes(path,bytes);
}
NativeUnlockChunk read_native_unlock_chunk(const std::filesystem::path& path){
    const auto bytes=read_component_bytes(path);
    return bytes.size()==0x280004?decode_native_profile_unlocks(bytes):decode_native_unlock_chunk(bytes);
}
void write_native_unlock_chunk(const std::filesystem::path& path,const NativeUnlockChunk& chunk){
    auto bytes=encode_native_unlock_chunk(chunk);
    if(skate3::io::exists(path)){
        const auto original=read_component_bytes(path);
        if(original.size()==0x280004)bytes=replace_native_profile_unlocks(original,chunk);
        else (void)decode_native_unlock_chunk(original);
    }
    atomic_save_bytes(path,bytes);
}

NativeUnlockChunk decode_native_unlock_chunk(std::span<const std::uint8_t> bytes){
    if(read_word(bytes,0)!=NativeUnlockChunk::tag)throw std::runtime_error("Native unlock chunk: wrong component tag");
    if(read_word(bytes,4)!=NativeUnlockChunk::version)throw std::runtime_error("Native unlock chunk: unsupported version");
    const auto size=read_word(bytes,8);
    if(size<16||size>bytes.size())throw std::runtime_error("Native unlock chunk: invalid stored size");
    bytes=bytes.first(size);
    NativeUnlockChunk result;result.reserved_header=read_word(bytes,12);
    std::size_t at=16;
    const auto tuple=[&](std::uint32_t width){
        if(read_word(bytes,at)!=width)throw std::runtime_error("Native unlock chunk: invalid tuple width");
        at+=4;
        if(width>bytes.size()-at)throw std::runtime_error("Native unlock chunk: truncated tuple");
        const auto start=at;at+=width;return start;
    };
    result.active_count=read_word(bytes,tuple(4));
    if(result.active_count>NativeUnlockChunk::capacity)throw std::runtime_error("Native unlock chunk: count exceeds native capacity");
    // SaveData writes all500 slots even when the active count is smaller. Keep
    // inactive bytes too, instead of silently rewriting original save contents.
    for(auto& record:result.records){
        record.category=read_word(bytes,tuple(4));
        record.name_hash=read_word(bytes,tuple(4));
        record.flag=bytes[tuple(1)];
    }
    if(bytes.size()-at!=5||read_word(bytes,at)!=0||bytes[at+4]!=0)
        throw std::runtime_error("Native unlock chunk: invalid terminator");
    return result;
}
std::vector<std::uint8_t> encode_native_unlock_chunk(const NativeUnlockChunk& chunk){
    if(chunk.active_count>NativeUnlockChunk::capacity)throw std::runtime_error("Native unlock chunk: count exceeds native capacity");
    std::vector<std::uint8_t> bytes;
    append_word(bytes,NativeUnlockChunk::tag);append_word(bytes,NativeUnlockChunk::version);
    append_word(bytes,0);append_word(bytes,chunk.reserved_header);
    integer_tuple(bytes,chunk.active_count);
    for(const auto& record:chunk.records){integer_tuple(bytes,record.category);integer_tuple(bytes,record.name_hash);append_word(bytes,1);bytes.push_back(record.flag);}
    bytes.insert(bytes.end(),5,0);
    const auto stored_size=static_cast<std::uint32_t>(bytes.size());
    for(unsigned i=0;i<4;++i)bytes[8+i]=static_cast<std::uint8_t>(stored_size>>(24-8*i));
    // EndWriteChunk and BeginReadChunk advance by16+aligned(stored size).
    bytes.resize(16+((bytes.size()+3)&~std::size_t(3)),0);
    return bytes;
}
}
