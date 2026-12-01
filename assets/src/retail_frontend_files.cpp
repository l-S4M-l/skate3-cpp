// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/io/long_path.hpp"
#include "skate3/assets/retail_frontend_files.hpp"
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace skate3::assets {
namespace {
std::string normalized(std::string_view s){std::string out(s);for(auto& c:out)c=c=='\\'?'/':char(std::tolower(static_cast<unsigned char>(c)));return out;}
}
RetailFrontendFiles::RetailFrontendFiles(const std::filesystem::path& root){
    // Same override order as the historical frontend preparation tool, now using
    // the common native archive reader at runtime.
    for(const char* name:{"fedata.big","fedynamic.big","miscboot.big"}){
        const auto path=root/name;if(!skate3::io::is_regular_file(path))continue;
        auto archive=std::make_unique<BigArchive>(path);const auto slot=archives_.size();
        for(std::size_t i=0;i<archive->entries().size();++i){auto key=normalized(archive->entries()[i].path);
            if(key.starts_with("data/fe/"))entries_.insert_or_assign(std::move(key),Entry{slot,i});}
        archives_.push_back(std::move(archive));
    }
    if(archives_.empty())throw std::runtime_error("Frontend: retail fedata.big / fedynamic.big / miscboot.big missing from "+root.string());
}
bool RetailFrontendFiles::contains(std::string_view path)const{return entries_.contains(normalized(path));}
std::vector<std::uint8_t> RetailFrontendFiles::read(std::string_view path)const{
    const auto it=entries_.find(normalized(path));if(it==entries_.end())throw std::runtime_error("Frontend: original archive entry missing: "+std::string(path));
    const auto& a=*archives_[it->second.archive];return a.read(a.entries()[it->second.entry]);
}
std::pair<std::vector<std::uint8_t>,std::vector<std::uint8_t>> RetailFrontendFiles::language(std::string_view name)const{
    const auto prefix="data/fe/languages/"+normalized(name)+"/";std::string category,histogram;
    for(const auto& [key,_]:entries_)if(key.starts_with(prefix)&&key.ends_with(".bin")){
        if(key.find("_histogram_")!=std::string::npos)histogram=key;
        else if(key.find("_global_")!=std::string::npos)category=key;
    }
    if(category.empty()||histogram.empty())throw std::runtime_error("Frontend: original language pair missing: "+std::string(name));
    return {read(category),read(histogram)};
}
}
