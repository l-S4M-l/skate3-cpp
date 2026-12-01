// SPDX-License-Identifier: GPL-3.0-only
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "skate3/missions/career_progress_save.hpp"
#include "skate3/io/long_path.hpp"
#include <chrono>
#include <fstream>
#include <limits>
#include <stdexcept>
namespace skate3::missions { namespace {
constexpr std::size_t max_size=8u*1024u*1024u;
constexpr std::uint32_t max_count=100000u,max_text=4096u;
void put(std::vector<std::uint8_t>& b,std::uint32_t v){for(int s=24;s>=0;s-=8)b.push_back(static_cast<std::uint8_t>(v>>s));}
std::uint32_t get(std::span<const std::uint8_t> b,std::size_t& p){if(p>b.size()||b.size()-p<4)throw std::runtime_error("Career sidecar: truncated word");auto v=(std::uint32_t(b[p])<<24)|(std::uint32_t(b[p+1])<<16)|(std::uint32_t(b[p+2])<<8)|b[p+3];p+=4;return v;}
std::uint32_t crc(std::span<const std::uint8_t> b){std::uint32_t c=0xffffffffu;for(auto x:b){c^=x;for(unsigned i=0;i<8;++i)c=(c>>1)^((c&1u)?0xedb88320u:0u);}return ~c;}
void write_set(std::vector<std::uint8_t>& b,const std::set<std::string>& s){if(s.size()>max_count)throw std::runtime_error("Career sidecar: too many entries");put(b,static_cast<std::uint32_t>(s.size()));for(const auto& x:s){if(x.empty()||x.size()>max_text||x.size()>std::numeric_limits<std::uint32_t>::max())throw std::runtime_error("Career sidecar: invalid identifier length");put(b,static_cast<std::uint32_t>(x.size()));b.insert(b.end(),x.begin(),x.end());}}
std::set<std::string> read_set(std::span<const std::uint8_t> b,std::size_t& p){auto n=get(b,p);if(n>max_count)throw std::runtime_error("Career sidecar: count limit");std::set<std::string> s;for(std::uint32_t i=0;i<n;++i){auto z=get(b,p);if(!z||z>max_text||p>b.size()||z>b.size()-p)throw std::runtime_error("Career sidecar: invalid or truncated identifier");std::string x(reinterpret_cast<const char*>(b.data()+p),z);p+=z;if(!s.insert(std::move(x)).second)throw std::runtime_error("Career sidecar: duplicate identifier");}return s;}
std::vector<std::uint8_t> read_file(const std::filesystem::path& p){skate3::io::ifstream f(p,std::ios::binary|std::ios::ate);if(!f)throw std::runtime_error("Career sidecar: cannot open file");auto n=f.tellg();if(n<26||static_cast<std::uint64_t>(n)>max_size)throw std::runtime_error("Career sidecar: invalid file size");std::vector<std::uint8_t>b(static_cast<std::size_t>(n));f.seekg(0);f.read(reinterpret_cast<char*>(b.data()),static_cast<std::streamsize>(b.size()));if(!f)throw std::runtime_error("Career sidecar: read failed");return b;}
void atomic_write(const std::filesystem::path& p,std::span<const std::uint8_t>b){if(!p.parent_path().empty())skate3::io::create_directories(p.parent_path());auto t=p;t+=L"."+std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count())+L".tmp";try{{skate3::io::ofstream f(t,std::ios::binary|std::ios::trunc);f.write(reinterpret_cast<const char*>(b.data()),static_cast<std::streamsize>(b.size()));f.close();if(!f)throw std::runtime_error("Career sidecar: write failed");}
#if defined(_WIN32)
if(!MoveFileExW(skate3::io::long_path(t).c_str(),skate3::io::long_path(p).c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Career sidecar: atomic replace failed");
#else
skate3::io::rename(t,p);
#endif
}catch(...){std::error_code ec;skate3::io::remove(t,ec);throw;}}
}
std::vector<std::uint8_t> encode_career_progress_sidecar(const CareerProgression::Snapshot&s){std::vector<std::uint8_t>b{'S','3','C','P'};put(b,career_progress_sidecar_version);write_set(b,s.available);write_set(b,s.completed);write_set(b,s.actions);write_set(b,s.fired);if(b.size()+4>max_size)throw std::runtime_error("Career sidecar: size limit");put(b,crc(b));return b;}
CareerProgression::Snapshot decode_career_progress_sidecar(std::span<const std::uint8_t>b){if(b.size()<26||b.size()>max_size)throw std::runtime_error("Career sidecar: invalid file size");if(b[0]!='S'||b[1]!='3'||b[2]!='C'||b[3]!='P')throw std::runtime_error("Career sidecar: bad magic");std::size_t p=4;if(get(b,p)!=career_progress_sidecar_version)throw std::runtime_error("Career sidecar: unsupported version");auto end=b.size()-4;std::size_t q=end;if(get(b,q)!=crc(b.first(end)))throw std::runtime_error("Career sidecar: checksum mismatch");auto a=read_set(b.first(end),p),c=read_set(b.first(end),p),d=read_set(b.first(end),p),e=read_set(b.first(end),p);if(p!=end)throw std::runtime_error("Career sidecar: trailing bytes");return {std::move(a),std::move(c),std::move(d),std::move(e)};}
std::optional<CareerProgression::Snapshot> load_career_progress_sidecar(const std::filesystem::path&p){if(!skate3::io::exists(p))return std::nullopt;return decode_career_progress_sidecar(read_file(p));}
void save_career_progress_sidecar(const std::filesystem::path&p,const CareerProgression::Snapshot&s){auto b=encode_career_progress_sidecar(s);atomic_write(p,b);}
} // namespace skate3::missions
