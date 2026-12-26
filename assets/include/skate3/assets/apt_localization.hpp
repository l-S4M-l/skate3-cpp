#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
namespace skate3::assets {
// Retail EA Localizer category plus its UCS2 histogram table.
class AptLocalization {
public:
    static AptLocalization parse(std::span<const std::uint8_t> category,
                                 std::span<const std::uint8_t> histogram);
    std::optional<std::u16string> find(std::string_view key) const;
    std::optional<std::u16string> find(std::uint32_t key_hash) const; // (a cutscene's subtitles name their texts by the hash)
    // Another category searched when this one has no key (a DLC's strings, packed with their own histogram).
    void set_fallback(std::shared_ptr<const AptLocalization> next) { fallback_ = std::move(next); }
private:
    std::unordered_map<std::uint32_t,std::vector<std::uint8_t>> packed_;
    std::vector<std::uint16_t> histogram_;
    std::shared_ptr<const AptLocalization> fallback_;
};
}
