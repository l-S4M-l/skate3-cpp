#include "skate3/assets/apt_localization.hpp"
#include <limits>
#include <stdexcept>
namespace skate3::assets {
namespace {
std::uint32_t le32(std::span<const std::uint8_t>b,std::size_t o){if(o>b.size()||b.size()-o<4)throw std::runtime_error("APT language: truncated u32");return std::uint32_t(b[o])|(std::uint32_t(b[o+1])<<8)|(std::uint32_t(b[o+2])<<16)|(std::uint32_t(b[o+3])<<24);}
std::uint32_t hash(std::string_view s){std::uint32_t h=0xffffffffu;for(unsigned char c:s)h=h*33u+c;return h;}
std::span<const std::uint8_t> chunk(std::span<const std::uint8_t>b,std::uint32_t id){if(le32(b,0)!=id)throw std::runtime_error("APT language: wrong chunk id");const auto n=le32(b,4);if(n>b.size()-8)throw std::runtime_error("APT language: bad chunk size");return b.subspan(8,n);}
}
AptLocalization AptLocalization::parse(std::span<const std::uint8_t> category,std::span<const std::uint8_t> histogram){
    AptLocalization out;const auto c=chunk(category,0x39000),h=chunk(histogram,0x39001);
    const auto count=le32(c,0),records=le32(c,4),strings=le32(c,8);
    if(count>(c.size()/8)||records>c.size()||std::uint64_t(records)+std::uint64_t(count)*8>c.size()||strings>c.size())throw std::runtime_error("APT language: invalid category table");
    for(std::uint32_t i=0;i<count;i++){const auto o=records+std::size_t(i)*8;const auto key=le32(c,o),off=le32(c,o+4);if(off>=c.size()-strings)throw std::runtime_error("APT language: string offset out of bounds");const auto start=strings+off;auto end=start;while(end<c.size()&&c[end])++end;if(end==c.size())throw std::runtime_error("APT language: unterminated packed string");out.packed_.emplace(key,std::vector<std::uint8_t>(c.begin()+start,c.begin()+end+1));}
    const auto hc=le32(h,0);if(std::uint64_t(hc)*2>h.size()-4)throw std::runtime_error("APT language: invalid histogram");out.histogram_.reserve(hc);for(std::uint32_t i=0;i<hc;i++)out.histogram_.push_back(std::uint16_t(h[4+i*2])|(std::uint16_t(h[5+i*2])<<8));return out;
}
std::optional<std::u16string> AptLocalization::find(std::string_view key)const{return find(hash(key));}
std::optional<std::u16string> AptLocalization::find(std::uint32_t key)const{
    const auto it=packed_.find(key);if(it==packed_.end())return fallback_?fallback_->find(key):std::nullopt;const auto& in=it->second;std::u16string out;std::size_t p=0;
    for(std::size_t n=0;n<4096&&p<in.size();++n){const auto b=in[p++];if(!b)break;std::uint16_t value=b;if(b>=128){const auto index=std::size_t(b);if(index>=histogram_.size())return std::nullopt;value=histogram_[index];if(value<128){if(!value)value=b;else{if(p>=in.size())return std::nullopt;const auto second=in[p++];if(second<128)value=0;else{const auto wi=std::size_t(128)*value+second-128;if(wi>=histogram_.size())return std::nullopt;value=histogram_[wi];}}}}if(value)out.push_back(static_cast<char16_t>(value));else if(!out.empty())break;}
    return out;
}
}
