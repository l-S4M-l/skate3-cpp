// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/io/long_path.hpp"
#include <cctype>
#include <future>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>

namespace skate3::assets {

AttribDatabase load_attrib_database(const std::filesystem::path& db_big) {
    const BigArchive big(db_big);
    const auto read = [&](std::string_view path) {
        const BigEntry* e = big.find(path);
        if (!e) throw std::runtime_error("db.big: missing " + std::string(path));
        return big.read(*e);
    };
    NameTable names;
    if (const BigEntry* report = big.find("data/db/skaterschema_summaryreport.txt")) {
        const auto text = big.read(*report);
        names.add_summary_report({reinterpret_cast<const char*>(text.data()), text.size()});
    }
    const auto schema_vlt = read("data/db/skaterschema.vlt"), schema_bin = read("data/db/skaterschema.bin");
    const auto coll_vlt = read("data/db/skatercollections.vlt"), coll_bin = read("data/db/skatercollections.bin");
    return AttribDatabase::load(schema_vlt, schema_bin, coll_vlt, coll_bin, std::move(names));
}

std::shared_ptr<const AttribDatabase> shared_attrib_database(const std::filesystem::path& db_big) {
    std::error_code ec;
    auto key = std::filesystem::absolute(db_big, ec).lexically_normal().generic_string();
    for (auto& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    key += '|' + std::to_string(skate3::io::file_size(db_big, ec));
    key += '|' + std::to_string(skate3::io::last_write_time(db_big, ec).time_since_epoch().count());
    static std::mutex mutex;
    static std::map<std::string, std::shared_future<std::shared_ptr<const AttribDatabase>>> cache;
    std::promise<std::shared_ptr<const AttribDatabase>> parse;
    std::shared_future<std::shared_ptr<const AttribDatabase>> result;
    bool parser = false;
    {
        const std::lock_guard lock(mutex);
        if (const auto it = cache.find(key); it != cache.end()) result = it->second;
        else { result = parse.get_future().share(); cache.emplace(key, result); parser = true; }
    }
    if (parser) {
        try {
            parse.set_value(std::make_shared<const AttribDatabase>(load_attrib_database(db_big)));
        } catch (...) {
            { const std::lock_guard lock(mutex); cache.erase(key); }
            parse.set_exception(std::current_exception());
        }
    }
    return result.get();
}

AttribDatabase load_attrib_database_with_dlc(const std::filesystem::path& db_big, const std::vector<std::filesystem::path>& dlc_bigs) {
    auto db = load_attrib_database(db_big);
    for (const auto& path : dlc_bigs) {
        try {
            const BigArchive big(path);
            for (const auto& e : big.entries()) {
                std::string lower = e.path;
                for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (!lower.starts_with("data/db/") || !lower.ends_with(".vlt") || lower.find("skaterschema") != std::string::npos) continue;
                const auto* bin = big.find(e.path.substr(0, e.path.size() - 4) + ".bin");
                if (!bin) continue;
                db.add_collections(big.read(e), big.read(*bin));
            }
        } catch (const std::exception&) {}
    }
    return db;
}

} // namespace skate3::assets
