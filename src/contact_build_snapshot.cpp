#include "skate3/contact_builder.hpp"
#include "skate3/io/long_path.hpp"
#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace skate3::research {
ContactBuildSnapshot read_contact_build_snapshot(const std::filesystem::path& path){
    std::array<std::uint8_t,596> bytes{};skate3::io::ifstream file(path,std::ios::binary);
    if(!file || !file.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(bytes.size())))throw std::runtime_error("Missing/truncated contact-build snapshot");
    if(file.peek()!=std::char_traits<char>::eof())throw std::runtime_error("Trailing contact-build snapshot bytes");
    constexpr std::array<std::uint8_t,8> magic={'S','K','3','C','B','0','0','1'};
    if(!std::equal(magic.begin(),magic.end(),bytes.begin()))throw std::runtime_error("Invalid contact-build snapshot magic");
    std::size_t at=8;const auto word=[&](bool little=false){std::uint32_t value=0;for(unsigned i=0;i<4;++i)value|=std::uint32_t(bytes[at++])<<((little?i:3-i)*8);return value;};
    if(word(true)!=1 || word(true)!=1)throw std::runtime_error("Unsupported contact-build version/scope");
    ContactBuildSnapshot capture;capture.origin=static_cast<Origin>(word(true));
    if(capture.origin!=Origin::synthetic && capture.origin!=Origin::external_unverified)throw std::runtime_error("Unknown contact-build origin");
    if(word(true)!=0)throw std::runtime_error("Nonzero contact-build reserved field");
    std::copy_n(bytes.begin()+at,32,capture.image_sha256.begin());at+=32;
    if(capture.origin==Origin::external_unverified && std::all_of(capture.image_sha256.begin(),capture.image_sha256.end(),[](auto b){return b==0;}))throw std::runtime_error("External contact-build capture needs image hash");
    const auto section=[&](auto& values){for(auto& value:values)value=word();};
    section(capture.input.words);capture.timestep=word();section(capture.expected.compiled);section(capture.expected.effective_mass);section(capture.expected.inverse_response);return capture;
}
}
