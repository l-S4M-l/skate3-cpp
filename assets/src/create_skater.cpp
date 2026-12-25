// SPDX-License-Identifier: GPL-3.0-only
// Create-A-Skater: a port of TU3's Sk8::FE::FrontEndState_CaC (FE state 15) and the part database / record / filters it reads.
// Every rule names its TU3 function; research/CREATE_A_SKATER.md has the evidence. HOST stand-ins are marked.
#include "skate3/assets/create_skater.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/cas_parts.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/cas_unlock_policy.hpp"
#include "skate3/assets/native_unlock_save.hpp"
#include "skate3/assets/profile_save.hpp"
#include "skate3/assets/save_cac_recipe.hpp"
#include "skate3/assets/save_icon_state.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <tuple>

namespace skate3::assets::cac {
namespace {
constexpr std::array<const char*, slot_count> kSlotNames{
    "Arm", "Leg", "Hair", "Rostral", "Torso", "Feet", "Accessory", "Equipment", "Skeleton", "Organ", "Misc", "SkateBoard",
    "SkateTruck", "SkateWheel", "Beard", "Pants", "Underwear", "Sock", "Hat", "Belt", "Glasses", "WristItem", "InnerTorso",
    "OuterTorso", "Piercings", "Jewellery"};
std::vector<std::string> split(const std::string& line, char sep) {
    std::vector<std::string> out;
    std::size_t a = 0;
    for (;;) {
        const auto b = line.find(sep, a);
        out.push_back(line.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) return out;
        a = b + 1;
    }
}
std::uint8_t flag_value(const std::string& v) {
    if (v == "-" || v.empty()) return missing8;
    std::string l = v;
    for (auto& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return (l == "true" || l == "yes" || l == "1") ? 1 : 0;
}
std::uint64_t hex64(std::string_view s) { return std::strtoull(std::string(s).c_str(), nullptr, 16); }
} // namespace

const char* slot_name(int slot) { return slot >= 0 && slot < slot_count ? kSlotNames[static_cast<std::size_t>(slot)] : "?"; }

const std::string& PartDb::string(std::uint16_t id) const {
    static const std::string empty;
    return id < strings_.size() ? strings_[id] : empty;
}
std::uint16_t PartDb::index(std::string_view text) const {
    const auto i = ids_.find(std::string(text));
    return i == ids_.end() ? missing16 : i->second;
}
const Part* PartDb::find(std::string_view model, std::string_view material) const {
    const auto i = by_id_.find(std::string(model) + ':' + std::string(material));
    return i == by_id_.end() ? nullptr : &parts[static_cast<std::size_t>(i->second)];
}
PartDb::Gender PartDb::gender(const Part& p) const {
    const auto& g = text(p, Field::gender);
    return g == "female" ? female : g == "male" ? male : unisex;
}
std::uint16_t PartDb::wear_style_group(const Part& p) const { // GetWearStyleGroupID 0x82DDD020
    if (p.fields[style_subcategory] != missing16) return p.fields[style_subcategory];
    return p.slot == hat ? p.fields[material_variant_name] : missing16;
}
std::vector<int> PartDb::wear_style_parts(const Part& p) const { // GetAllPartsInWearStyleGroup 0x82DDB908
    const auto key = wear_style_group(p);
    if (key == missing16) return {p.index};
    std::vector<int> out;
    for (const int i : by_slot[static_cast<std::size_t>(p.slot)]) {
        const auto& c = parts[static_cast<std::size_t>(i)];
        if (c.fields[Field::gender] == p.fields[Field::gender] && wear_style_group(c) == key) out.push_back(i);
    }
    return out;
}
void PartDb::clear() {
    parts.clear();
    for (auto& s : by_slot) s.clear();
    strings_.clear();
    ids_.clear();
    by_id_.clear();
    mounted_ = {0};
    loaded_ = 0;
}
std::uint16_t PartDb::intern(const std::string& v) {
    if (v == "-" || v.empty()) return missing16;
    const auto [it, added] = ids_.try_emplace(v, static_cast<std::uint16_t>(strings_.size()));
    if (added) strings_.push_back(v);
    return it->second;
}
void PartDb::add(Part p) {
    p.index = static_cast<int>(parts.size());
    by_slot[static_cast<std::size_t>(p.slot)].push_back(p.index);
    by_id_[p.model + ':' + p.material] = p.index;
    parts.push_back(std::move(p));
}
bool PartDb::dlc_owned(const Part& p) const {
    const auto& id = text(p, dlc_id);
    if (id.empty()) return true;
    const int version = std::atoi(id.c_str()); // GetParts: ConvertAToI(DlcID) -> sub_825806C8
    return version <= loaded_ && std::find(mounted_.begin(), mounted_.end(), version) != mounted_.end();
}
namespace {
// tools/cas/cas_export.py's column names (FLAGS, STRINGS, FLOAT4): the cas_db ud names of Part's flags / fields / stamps
constexpr std::array<const char*, flag_count> kFlagNames{
    "IsColourizable", "IsDefault", "IsDefaultWearStyle", "IsLayeredType", "IsLogoable", "IsNecklaceRemoved", "IsSkinned",
    "IsTattooViewingChoice", "IsUsedInGame"};
constexpr std::array<const char*, field_count> kFieldNames{
    "AlternateMaterialName", "ArmModelRequired", "ArmModelType", "CostCategory", "CostumeID", "DeckColour", "DescriptionID",
    "DlcID", "EyebrowColour", "EyebrowStyle", "EyeColour", "FacialHairColour", "FacialHairStyle", "Gender", "HairlineShadowColour",
    "HairlineShadowStyle", "HairModelType", "HairStyle", "HatOrientation", "HatType", "InnerCutType", "InnerCutTypeRequired",
    "LegModelRequired", "LegModelType", "Location", "ManufacturerID", "MaterialVariantName", "ModelName", "OuterTorsoMaterial",
    "OuterTorsoModel", "RequiresHairlineShadowStyle", "RequiresHairModelType", "RequiresRemovalOfComponents",
    "RequiresSockStyle", "SkinNormal", "SkinTone", "SockStyle", "SponsorUnlock", "StyleSubcategory", "SupportsWristItem",
    "TattooCategory", "TopType", "Unlock", "WearStyle"};
constexpr std::array<const char*, 5> kStampNames{"StampBorderConstraint", "StampUVConstraintQ1", "StampUVConstraintQ2",
                                                 "StampUVConstraintQ3", "StampUVConstraintQ4"};
void read_float4(const std::string& v, std::array<float, 4>& s) {
    if (v == "-" || v.empty()) return;
    std::istringstream fs(v);
    char comma;
    fs >> s[0] >> comma >> s[1] >> comma >> s[2] >> comma >> s[3];
}
std::string hex16_id(std::uint64_t v) {
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(v));
    return out;
}
} // namespace
bool PartDb::load(const CasDb& db, std::vector<int> mounted, int loaded) {
    clear();
    mounted_ = std::move(mounted);
    loaded_ = loaded;
    for (const auto asset : db.model_order) {
        const auto& m = db.models.at(asset);
        const int slot = static_cast<int>(std::find(kSlotNames.begin(), kSlotNames.end(), m.slot) - kSlotNames.begin());
        if (slot >= slot_count) continue;
        const auto lod0 = std::find_if(m.lods.begin(), m.lods.end(), [](const CasDbModel::Lod& l) { return l.index == 0; });
        if (lod0 == m.lods.end()) continue;
        for (const auto& inst : lod0->instances)
            for (const auto& [material, variant] : inst) {
                std::unordered_map<std::string, std::string> f = m.attributes; // the model's ud, the material's non-empty ones over it
                if (const auto mat = db.materials.find(material); mat != db.materials.end())
                    for (const auto& [k, v] : mat->second.attributes)
                        if (!v.empty()) f[k] = v;
                if (f["ModelName"].empty()) f["ModelName"] = m.name;
                f["MaterialVariantName"] = variant;
                const auto value = [&](const char* k) {
                    const auto at = f.find(k);
                    std::string v = at == f.end() ? std::string() : at->second;
                    for (auto& c : v) if (c == '\t' || c == '\n') c = ' '; // cas_export.py cell()
                    return v;
                };
                Part p;
                p.slot = slot;
                p.model = hex16_id(asset);
                p.material = hex16_id(material);
                const auto cost = value("Cost");
                p.cost = cost.empty() ? 0xFFFFFFFFu : static_cast<std::uint32_t>(std::strtoul(cost.c_str(), nullptr, 10));
                for (int k = 0; k < flag_count; ++k) p.flags[static_cast<std::size_t>(k)] = flag_value(value(kFlagNames[static_cast<std::size_t>(k)]));
                for (int k = 0; k < field_count; ++k) p.fields[static_cast<std::size_t>(k)] = intern(value(kFieldNames[static_cast<std::size_t>(k)]));
                for (std::size_t k = 0; k < p.stamp.size(); ++k) read_float4(value(kStampNames[k]), p.stamp[k]);
                // GetThumbnailPath: feet use the skater's gender ('*'), gendered parts their own
                const auto gender = value("Gender");
                std::string thumb = (m.slot == "Feet" ? std::string("*/") : gender == "male" || gender == "female" ? gender + "/" : std::string()) +
                                    m.slot + "/" + m.name + "_" + variant;
                for (auto& c : thumb) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                p.thumbnail = thumb;
                add(std::move(p));
            }
    }
    return !parts.empty();
}
namespace {
// Big-endian, bounds-checked reads over the cas_db .recipe.
struct RecipeIn {
    std::span<const std::uint8_t> b;
    std::size_t at = 0;
    void need(std::size_t o, std::size_t n) const {
        if (o > b.size() || b.size() - o < n) throw std::runtime_error("cas_db recipe: truncated at " + std::to_string(o));
    }
    std::uint32_t u32_at(std::size_t o) const {
        need(o, 4);
        return std::uint32_t(b[o]) << 24 | std::uint32_t(b[o + 1]) << 16 | std::uint32_t(b[o + 2]) << 8 | b[o + 3];
    }
    std::uint16_t u16_at(std::size_t o) const { need(o, 2); return static_cast<std::uint16_t>(b[o] << 8 | b[o + 1]); }
    std::uint64_t u64_at(std::size_t o) const { return std::uint64_t(u32_at(o)) << 32 | u32_at(o + 4); }
    std::uint8_t u8() { need(at, 1); return b[at++]; }
    std::uint32_t u32() { const auto v = u32_at(at); at += 4; return v; }
    void skip(std::size_t n) { need(at, n); at += n; }
    void skip_str() { skip(u32()); }
    static std::size_t align16(std::size_t o) { return (o + 15) & ~std::size_t(15); }
};
} // namespace
bool PartDb::load_recipe(std::span<const std::uint8_t> recipe, std::vector<int> mounted, int loaded) {
    clear();
    mounted_ = std::move(mounted);
    loaded_ = loaded;
    RecipeIn in{recipe};
    // CharacterEntity::Unpack 0x82C277B0 (via LoadSchemaFromByteStream 0x82C2A1D8): the schema - the lists CharacterEntity::Pack
    // writes (save_cac_recipe.cpp): version, name, type, two words, then per component slot its models, LODs, material groups and
    // textures; hasCustomizations (0 in the database), padding to 4 and the byte count before it.
    in.u32();
    in.skip_str();
    in.skip(12);
    for (std::uint32_t lists = in.u32(); lists--;) {
        in.skip_str();
        for (std::uint32_t assets = in.u32(); assets--;) {
            in.skip(8);
            for (std::uint32_t lods = in.u32(); lods--;) {
                in.skip(17);
                for (std::uint32_t groups = in.u32(); groups--;)
                    for (std::uint32_t mats = in.u32(); mats--;) {
                        in.skip(8);
                        for (std::uint32_t tex = in.u32(); tex--;) { in.skip_str(); in.skip(8); }
                    }
            }
        }
    }
    if (in.u8() != 0) throw std::runtime_error("cas_db recipe: the database carries customizations");
    while (in.at % 4) in.skip(1);
    if (const auto size = in.u32(); size != in.at - 4) throw std::runtime_error("cas_db recipe: schema size mismatch");
    // CACPartDB::Initialize 0x82DDC668: the string container at the next 16-byte boundary (CACDBStringContainer::Init
    // 0x82DDD6E8: u32 count, count u32 file offsets - one below the container start is +0x10000 - and the NUL-terminated strings).
    const std::size_t strings_at = RecipeIn::align16(in.at);
    const auto count = in.u32_at(strings_at);
    if (count >= missing16) throw std::runtime_error("cas_db recipe: bad string count");
    std::size_t last = strings_at;
    strings_.reserve(count);
    for (std::uint32_t k = 0; k < count; ++k) {
        std::size_t o = in.u32_at(strings_at + 4 + 4 * std::size_t(k));
        if (o < strings_at) o += 0x10000;
        in.need(o, 1);
        const auto end = std::find(recipe.begin() + static_cast<std::ptrdiff_t>(o), recipe.end(), std::uint8_t{0});
        if (end == recipe.end()) throw std::runtime_error("cas_db recipe: unterminated string");
        strings_.emplace_back(recipe.begin() + static_cast<std::ptrdiff_t>(o), end);
        ids_.try_emplace(strings_.back(), static_cast<std::uint16_t>(k)); // the reverse lookup keeps the first (GetIndex 0x82DDD7D8)
        last = std::max(last, static_cast<std::size_t>(end - recipe.begin()));
    }
    // ... then the part container at the next 16-byte boundary: u32 count, u32 version (9: RawPartDataV6, Init_V6 0x82DDD178;
    // 8 is the older V5 layout, not in the retail files), the InternalPartsFileHeader (26 u32 per-PARTSLOT counts, 26 u32 first
    // indices; GetParts 0x82DDB830 walks [first, first + count)) and, at the next 16-byte boundary, the 208-byte records.
    const std::size_t container = RecipeIn::align16(last + 1);
    const auto n = in.u32_at(container), version = in.u32_at(container + 4);
    if (version != 9) throw std::runtime_error("cas_db recipe: part container version " + std::to_string(version) + " (only 9 is read)");
    std::array<std::uint32_t, slot_count> slot_count_of{}, slot_first{};
    std::uint64_t total = 0;
    for (std::size_t s = 0; s < slot_count; ++s) {
        slot_count_of[s] = in.u32_at(container + 8 + 4 * s);
        slot_first[s] = in.u32_at(container + 8 + 4 * (slot_count + s));
        total += slot_count_of[s];
        if (std::uint64_t(slot_first[s]) + slot_count_of[s] > n) throw std::runtime_error("cas_db recipe: bad part header");
    }
    if (total != n) throw std::runtime_error("cas_db recipe: part header counts do not add up");
    const std::size_t raw = RecipeIn::align16(container + 8 + 8 * slot_count);
    in.need(raw, std::size_t(n) * 208);
    // RawPartDataV6 (CACPart::SetUp 0x82DDE1B8): u64 model +0, u64 material +8, u32 cost +16, five float4 +20 (StampBorder-
    // Constraint, StampUVConstraintQ1..Q4), u8 ComponentType +100, nine u8 flags +101, 44 u16 string ids +110.
    std::vector<std::array<std::uint16_t, field_count>> fields(n);
    for (std::uint32_t k = 0; k < n; ++k)
        for (int f = 0; f < field_count; ++f) fields[k][static_cast<std::size_t>(f)] = in.u16_at(raw + 208 * std::size_t(k) + 110 + 2 * std::size_t(f));
    const auto index_of = [&](std::string_view s) { return index(s); };
    // The part hacks Init_V6 applies (applyPartHacks: CASSimManager 0x82543AE8 passes true; sub_82DDD2F8), per the header's slot ranges.
    const auto each = [&](int slot, auto&& f) {
        for (std::uint32_t k = slot_first[static_cast<std::size_t>(slot)], e = k + slot_count_of[static_cast<std::size_t>(slot)]; k < e; ++k)
            f(k, raw + 208 * std::size_t(k));
    };
    each(hair, [&](std::uint32_t k, std::size_t) { // a hair with no RequiresHairlineShadowStyle asks for "0"
        if (fields[k][requires_hairline_shadow_style] == missing16) fields[k][requires_hairline_shadow_style] = index_of("0");
    });
    each(rostral, [&](std::uint32_t k, std::size_t) { // a head with no HairlineShadowStyle has "0"
        if (fields[k][hairline_shadow_style] == missing16) fields[k][hairline_shadow_style] = index_of("0");
    });
    each(skate_board, [&](std::uint32_t k, std::size_t r) { // the After Dark Bloodshed deck: the dark clothing pack's unlock
        if (in.u32_at(r + 12) == 0x00080127u && in.u32_at(r + 4) == 0x8B8359DAu) {
            auto id = index_of("cac_dlc_unlock_dark_clothing_pack"); // AddExtaSring 0x82DDD990: the existing id, else a new one
            if (id == missing16) { strings_.emplace_back("cac_dlc_unlock_dark_clothing_pack"); id = static_cast<std::uint16_t>(strings_.size() - 1); ids_.try_emplace(strings_.back(), id); }
            fields[k][unlock] = id;
        }
    });
    each(outer_torso, [&](std::uint32_t k, std::size_t r) { // the Holborn long-sleeve tees: brand "analog"
        const auto material_low = in.u32_at(r + 12);
        if (material_low == 1521031u || material_low == 132646u) fields[k][manufacturer_id] = index_of("analog");
    });
    for (std::uint32_t k = 0; k < n; ++k) {
        const std::size_t r = raw + 208 * std::size_t(k);
        Part p;
        p.slot = recipe[r + 100];
        if (p.slot >= slot_count) throw std::runtime_error("cas_db recipe: bad ComponentType");
        p.model = hex16_id(in.u64_at(r));
        p.material = hex16_id(in.u64_at(r + 8));
        p.cost = in.u32_at(r + 16);
        for (std::size_t s = 0; s < p.stamp.size(); ++s)
            for (std::size_t c = 0; c < 4; ++c) p.stamp[s][c] = std::bit_cast<float>(in.u32_at(r + 20 + 16 * s + 4 * c));
        for (std::size_t f = 0; f < flag_count; ++f) p.flags[f] = recipe[r + 101 + f];
        p.fields = fields[k];
        // GetThumbnailPath 0x82604958: "<gender>\<slot>\<ModelName>_<MaterialVariantName>" lower case; feet take the skater's gender
        const auto& g = text(p, Field::gender);
        std::string thumb = (p.slot == feet ? std::string("*/") : g == "male" || g == "female" ? g + "/" : std::string()) + kSlotNames[static_cast<std::size_t>(p.slot)] +
                            "/" + text(p, model_name) + "_" + text(p, material_variant_name);
        for (auto& c : thumb) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        p.thumbnail = std::move(thumb);
        add(std::move(p));
    }
    return !parts.empty();
}
bool PartDb::load(const std::filesystem::path& file) {
    skate3::io::ifstream in(file);
    if (!in) return false;
    clear();
    std::string line;
    std::getline(in, line); // header
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto c = split(line, '\t');
        if (c.size() < 4 + flag_count + field_count + 5 + 1) continue;
        Part p;
        p.slot = static_cast<int>(std::find(kSlotNames.begin(), kSlotNames.end(), c[0]) - kSlotNames.begin());
        if (p.slot >= slot_count) continue;
        p.model = c[1];
        p.material = c[2];
        p.cost = c[3] == "-" ? 0xFFFFFFFFu : static_cast<std::uint32_t>(std::strtoul(c[3].c_str(), nullptr, 10));
        std::size_t k = 4;
        for (auto& f : p.flags) f = flag_value(c[k++]);
        for (auto& f : p.fields) f = intern(c[k++]);
        for (auto& s : p.stamp) read_float4(c[k++], s);
        p.thumbnail = c[k];
        add(std::move(p));
    }
    return !parts.empty();
}

bool AttribDb::load(const std::filesystem::path& file) {
    skate3::io::ifstream in(file);
    if (!in) return false;
    all_.clear();
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto c = split(line, '\t');
        if (c.size() < 5 || c[0] != "coll") continue;
        Collection r{c[1], c[2], c[3] == "-" ? "" : c[3], c[4] == "-" ? "" : c[4], {}};
        for (std::size_t i = 5; i < c.size(); ++i) {
            const auto eq = c[i].find('=');
            if (eq != std::string::npos) r.fields[field_key(c[i].substr(0, eq))] = c[i].substr(eq + 1);
        }
        all_.push_back(std::move(r));
    }
    index();
    return !all_.empty();
}
void AttribDb::index() {
    by_key_.clear();
    for (std::size_t i = 0; i < all_.size(); ++i) by_key_.emplace(all_[i].cls + '\n' + std::to_string(hex64(all_[i].key)), i);
}
std::uint64_t AttribDb::key_of(std::string_view name) {
    if (name.size() == 21 && name.starts_with("Hash_")) return hex64(name.substr(5));
    return attrib_hash64(name);
}
std::string AttribDb::field_key(std::string_view name) { return attrib_hex_name(key_of(name)); }
const Collection* AttribDb::find(std::string_view cls, std::string_view name) const {
    return by_key(cls, key_of(name)); // an Attrib collection key is the hash of its name
}
const Collection* AttribDb::by_key(std::string_view cls, std::uint64_t key) const {
    const auto at = by_key_.find(std::string(cls) + '\n' + std::to_string(key));
    return at == by_key_.end() ? nullptr : &all_[at->second];
}
std::vector<const Collection*> AttribDb::of_class(std::string_view cls) const {
    std::vector<const Collection*> out;
    for (const auto& c : all_) if (c.cls == cls) out.push_back(&c);
    return out;
}
std::string AttribDb::field(const Collection& c, std::string_view name) const {
    const auto key = field_key(name);
    for (const Collection* at = &c; at;) {
        if (const auto i = at->fields.find(key); i != at->fields.end()) return i->second;
        at = at->parent.empty() ? nullptr : find(at->cls, at->parent);
    }
    return {};
}

bool Record::load(const std::filesystem::path& file, const PartDb& db) {
    skate3::io::ifstream in(file);
    if (!in) return false;
    installed.fill(-1);
    stamps.clear();
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto c = split(line, '\t');
        if (c.empty()) continue;
        const auto num = [&](std::size_t i) { return i < c.size() ? std::atof(c[i].c_str()) : 0.0; };
        if (c[0] == "male") male = num(1) != 0.0;
        else if (c[0] == "part" && c.size() >= 4) {
            if (const auto* p = db.find(c[2], c[3])) installed[static_cast<std::size_t>(p->slot)] = p->index;
        } else if (c[0] == "truck") truck = static_cast<float>(num(1));
        else if (c[0] == "wheel") wheel = static_cast<float>(num(1));
        else if (c[0] == "stance") stance = static_cast<int>(num(1));
        else if (c[0] == "style") style = static_cast<int>(num(1));
        else if (c[0] == "posture") posture = static_cast<int>(num(1));
        else if (c[0] == "gestures" && c.size() >= 5) for (int i = 0; i < 4; ++i) gestures[static_cast<std::size_t>(i)] = static_cast<int>(num(1 + static_cast<std::size_t>(i)));
        else if (c[0] == "morph" && c.size() >= 3) { const auto z = static_cast<std::size_t>(num(1)); if (z < morphs.size()) morphs[z] = static_cast<float>(num(2)); }
        else if (c[0] == "colour" && c.size() >= 3) { const auto z = static_cast<std::size_t>(num(1)); if (z < colours.size()) colours[z] = c[2]; }
        else if (c[0] == "stamp" && c.size() == 4 && num(1) >= 0 && num(1) <= 4) set_stamp(static_cast<int>(num(1)), c[2], c[3]); // key, path, material
        else if (c[0] == "location" && c.size() >= 3) { const auto z = static_cast<std::size_t>(num(1)); if (z < locations.size()) locations[z] = static_cast<int>(num(2)); }
        else if (c[0] == "placement" && c.size() >= 6) {
            const auto z = static_cast<std::size_t>(num(1));
            if (z < placements.size()) for (std::size_t k = 0; k < 4; ++k) placements[z][k] = static_cast<float>(num(2 + k));
        } else if (c[0] == "topless") topless = num(1) != 0.0;
        else if (c[0] == "body" && c.size() >= 2) body = c[1];
    }
    return true;
}
void Record::save(const std::filesystem::path& file, const PartDb& db) const {
    skate3::io::create_directories(file.parent_path());
    skate3::io::ofstream out(file);
    out << "male\t" << (male ? 1 : 0) << '\n';
    for (int s = 0; s < slot_count; ++s)
        if (const int i = installed[static_cast<std::size_t>(s)]; i >= 0)
            out << "part\t" << slot_name(s) << '\t' << db.parts[static_cast<std::size_t>(i)].model << '\t' << db.parts[static_cast<std::size_t>(i)].material << '\n';
    out << "truck\t" << truck << "\nwheel\t" << wheel << "\nstance\t" << stance << "\nstyle\t" << style << "\nposture\t" << posture << '\n';
    out << "gestures\t" << gestures[0] << '\t' << gestures[1] << '\t' << gestures[2] << '\t' << gestures[3] << '\n';
    for (std::size_t z = 0; z < morphs.size(); ++z) out << "morph\t" << z << '\t' << morphs[z] << '\n';
    for (std::size_t z = 0; z < colours.size(); ++z) if (!colours[z].empty()) out << "colour\t" << z << '\t' << colours[z] << '\n';
    for (const auto& s : stamps) out << "stamp\t" << s.key << '\t' << s.path << '\t' << s.material << '\n';
    for (std::size_t z = 0; z < locations.size(); ++z) out << "location\t" << z << '\t' << locations[z] << '\n';
    for (std::size_t z = 0; z < placements.size(); ++z)
        out << "placement\t" << z << '\t' << placements[z][0] << '\t' << placements[z][1] << '\t' << placements[z][2] << '\t' << placements[z][3] << '\n';
    out << "topless\t" << (topless ? 1 : 0) << '\n';
    out << "body\t" << body << '\n';
}
void Record::set_stamp(int key, std::string path, std::string material) { // Customizations::SetTextureStampInfo 0x82C2C9A0
    for (auto& s : stamps) if (s.key == key) { s.path = std::move(path); s.material = std::move(material); return; }
    if (stamps.size() < 5) stamps.push_back({key, std::move(path), std::move(material)});
}
} // namespace skate3::assets::cac

namespace skate3::assets {
using namespace cac;
namespace {
// FrontEndState_CaC's part filters (IFECACFilter vtables 0x82304308..0x82304710); the option table names one per option.
enum Filter : int {
    f_none, f_hats, f_feet, f_accessories, f_decks, f_trucks, f_wheels, f_pants, f_glasses, f_wrist, f_piercings, f_jewellery,
    f_tshirts, f_button_shirts, f_hoodies, f_jackets, f_sweaters, f_socks, f_ear_left, f_ear_right, f_brow_left, f_brow_right,
    f_nose_left, f_nose_middle, f_nose_right, f_lip,
    // set by SetScreenState for the Body Mods selectors
    f_hair_style, f_facial_hair_style, f_eyebrow_style, f_skin_normal,
    // the Filters menu (options 105..110)
    f_all, f_new, f_owned, f_brands, f_locked, f_dlc};
struct OptionDef {
    const char* title; const char* desc; int sub; Filter filter; const char* type;
    std::uint64_t morph_key, camera_key, body_key;
};
// FrontEndState_CaC option table (this+64, ctor 0x825F4B98), generated from the image (research/private/cas/gen_tables.py).
constexpr OptionDef kOptions[] = {
    {"ID_CAC_BACKALLEY_PETES_TITLE", "ID_CAC_BACKALLEY_PETES_DESC", 17, f_none, "option", 0, 0, 0}, // 0
    {"ID_CAC_SLAPPYS_MERCH_TITLE", "ID_CAC_SLAPPYS_MERCH_DESC", 1, f_none, "option", 0, 0, 0}, // 1
    {"ID_CAC_ACCESSORIES_TITLE", nullptr, 2, f_none, "", 0, 0, 0}, // 2
    {"ID_CAC_SKATEBOARDS_TITLE", nullptr, 3, f_none, "", 0, 0, 0}, // 3
    {"ID_CAC_HATS_TITLE", nullptr, 10, f_hats, "", 0, 0x256799DCA03F926Dull, 0xAD454A0ECD0E2EDFull}, // 4
    {"ID_CAC_TSHIRTS_TITLE", nullptr, 10, f_tshirts, "", 0, 0x1CDBC33D837B77BFull, 0xAD454A0ECD0E2EDFull}, // 5
    {"ID_CAC_BUTTONSHIRTS_TITLE", nullptr, 10, f_button_shirts, "", 0, 0x1CDBC33D837B77BFull, 0xAD454A0ECD0E2EDFull}, // 6
    {"ID_CAC_HOODIES_TITLE", nullptr, 10, f_hoodies, "", 0, 0x1CDBC33D837B77BFull, 0xAD454A0ECD0E2EDFull}, // 7
    {"ID_CAC_JACKETS_TITLE", nullptr, 10, f_jackets, "", 0, 0x1CDBC33D837B77BFull, 0xAD454A0ECD0E2EDFull}, // 8
    {"ID_CAC_SWEATERS_TITLE", nullptr, 10, f_sweaters, "", 0, 0x1CDBC33D837B77BFull, 0xAD454A0ECD0E2EDFull}, // 9
    {"ID_CAC_LEGS_TITLE", nullptr, 10, f_pants, "", 0, 0xDB2F5ED81CBD0EEBull, 0xAD454A0ECD0E2EDFull}, // 10
    {"ID_CAC_SHOES_TITLE", nullptr, 10, f_feet, "", 0, 0xBFA91A11EC028D11ull, 0xAD454A0ECD0E2EDFull}, // 11
    {"ID_CAC_SOCKS_TITLE", nullptr, 10, f_socks, "", 0, 0xBFA91A11EC028D11ull, 0xAD454A0ECD0E2EDFull}, // 12
    {"ID_CAC_GLASSES_TITLE", nullptr, 10, f_glasses, "", 0, 0x613E62F9184DD337ull, 0xAD454A0ECD0E2EDFull}, // 13
    {"ID_CAC_WRIST_TITLE", nullptr, 10, f_wrist, "", 0, 0x1B0120761B9612CBull, 0x91098B2B2461D2DCull}, // 14
    {"ID_CAC_BOARDS_TITLE", nullptr, 10, f_decks, "", 0, 0xA9A4A1C434A3E055ull, 0xAD454A0ECD0E2EDFull}, // 15
    {"ID_CAC_TRUCKS_TITLE", nullptr, 10, f_trucks, "", 0, 0xE0256CC5C0334E22ull, 0xAD454A0ECD0E2EDFull}, // 16
    {"ID_CAC_WHEELS_TITLE", nullptr, 10, f_wheels, "", 0, 0xCC37C25A08447470ull, 0x03B710C80E1AC13Eull}, // 17
    {"ID_CAC_BOARDGRAPHICS_TITLE", nullptr, 10, f_none, "", 0, 0, 0}, // 18
    {"ID_CAC_UPPER_BODY_TATTOO", nullptr, 4, f_none, "option", 0, 0, 0}, // 19
    {"ID_CAC_LOWER_BODY_TATTOO", nullptr, 5, f_none, "option", 0, 0, 0}, // 20
    {"ID_CAC_TATTOO_CATEGORY_01", nullptr, -1, f_none, "option", 0, 0, 0}, // 21
    {"ID_CAC_TATTOO_CATEGORY_02", nullptr, -1, f_none, "option", 0, 0, 0}, // 22
    {"ID_CAC_TATTOO_CATEGORY_03", nullptr, -1, f_none, "option", 0, 0, 0}, // 23
    {"ID_CAC_TATTOO_CATEGORY_04", nullptr, -1, f_none, "option", 0, 0, 0}, // 24
    {"ID_CAC_TATTOO_CATEGORY_05", nullptr, -1, f_none, "option", 0, 0, 0}, // 25
    {"ID_CAC_TATTOO_CATEGORY_06", nullptr, -1, f_none, "option", 0, 0, 0}, // 26
    {"ID_CAC_CUSTOMGRAPHIC_UPPERTATTOO_FRONT", nullptr, -1, f_none, "option", 0, 0x1CDBC33D837B77BFull, 0xAD454A0ECD0E2EDFull}, // 27
    {"ID_CAC_CUSTOMGRAPHIC_UPPERTATTOO_BACK", nullptr, -1, f_none, "option", 0, 0x1CDBC33D837B77BFull, 0xAD454A0ECD0E2EDFull}, // 28
    {"ID_CAC_CUSTOMGRAPHIC_UPPERTATTOO_LEFTARM", nullptr, -1, f_none, "option", 0, 0x1CDBC33D837B77BFull, 0xAD454A0ECD0E2EDFull}, // 29
    {"ID_CAC_CUSTOMGRAPHIC_UPPERTATTOO_RIGHTARM", nullptr, -1, f_none, "option", 0, 0x1CDBC33D837B77BFull, 0xAD454A0ECD0E2EDFull}, // 30
    {"ID_CAC_CUSTOMGRAPHIC_LOWERATTOO_LEFTLEG", nullptr, -1, f_none, "option", 0, 0xDB2F5ED81CBD0EEBull, 0xAD454A0ECD0E2EDFull}, // 31
    {"ID_CAC_CUSTOMGRAPHIC_LOWERATTOO_RIGHTLEG", nullptr, -1, f_none, "option", 0, 0xDB2F5ED81CBD0EEBull, 0xAD454A0ECD0E2EDFull}, // 32
    {"ID_CAC_PIERCINGS_TITLE", nullptr, 9, f_none, "", 0, 0, 0}, // 33
    {"ID_CAC_PIERCINGS_TITLE", nullptr, 10, f_piercings, "", 0, 0x613E62F9184DD337ull, 0xAD454A0ECD0E2EDFull}, // 34
    {"ID_CAC_PIERCINGS_LEFTEAR_TITLE", nullptr, 10, f_ear_left, "", 0, 0x1D2BD97F603C84CEull, 0xAD454A0ECD0E2EDFull}, // 35
    {"ID_CAC_PIERCINGS_RIGHTEAR_TITLE", nullptr, 10, f_ear_right, "", 0, 0x3D4379D38E4E834Eull, 0xAD454A0ECD0E2EDFull}, // 36
    {"ID_CAC_PIERCINGS_LEFTBROW_TITLE", nullptr, 10, f_brow_left, "", 0, 0x276832C2190BB63Eull, 0xAD454A0ECD0E2EDFull}, // 37
    {"ID_CAC_PIERCINGS_RIGHTBROW_TITLE", nullptr, 10, f_brow_right, "", 0, 0xBC0BD0D7B560DF0Full, 0xAD454A0ECD0E2EDFull}, // 38
    {"ID_CAC_PIERCINGS_LEFTNOSE_TITLE", nullptr, 10, f_nose_left, "", 0, 0xFCAAF08A6FA8BE00ull, 0xAD454A0ECD0E2EDFull}, // 39
    {"ID_CAC_PIERCINGS_MIDDLENOSE_TITLE", nullptr, 10, f_nose_middle, "", 0, 0xCF2B12526927BACAull, 0xAD454A0ECD0E2EDFull}, // 40
    {"ID_CAC_PIERCINGS_RIGHTNOSE_TITLE", nullptr, 10, f_nose_right, "", 0, 0xD99E3068BF713C37ull, 0xAD454A0ECD0E2EDFull}, // 41
    {"ID_CAC_PIERCINGS_LIP_TITLE", nullptr, 10, f_lip, "", 0, 0x3E90675C017CB7EBull, 0xAD454A0ECD0E2EDFull}, // 42
    {"ID_CAC_NECKLACES_TITLE", nullptr, 10, f_jewellery, "", 0, 0x3D35B410F999F142ull, 0xAD454A0ECD0E2EDFull}, // 43
    {"ID_CAC_RINGS_TITLE", nullptr, 10, f_accessories, "", 0, 0x3EAB49A431AB6160ull, 0x3EAB49A431AB6160ull}, // 44
    {"ID_CAC_FINISHED_TITLE", nullptr, -1, f_none, "", 0, 0, 0}, // 45
    {"ID_CAC_SKATE_STYLE_TITLE", "ID_CAC_SKATE_STYLE_DESC", 16, f_none, "option", 0, 0, 0}, // 46
    {"ID_CAC_LABEL_TRUCK_TIGHTNESS", "ID_CAC_LABEL_TRUCK_DESC", -1, f_none, "slider", 0, 0, 0}, // 47
    {"ID_CAC_LABEL_WHEEL_STIFFNESS", "ID_CAC_LABEL_WHEEL_DESC", -1, f_none, "slider", 0, 0, 0}, // 48
    {nullptr, "ID_CAC_SKATE_GESTURE_DESC", -1, f_none, "category", 0, 0, 0}, // 49
    {nullptr, "ID_CAC_SKATE_GESTURE_DESC", -1, f_none, "category", 0, 0, 0}, // 50
    {nullptr, "ID_CAC_SKATE_GESTURE_DESC", -1, f_none, "category", 0, 0, 0}, // 51
    {nullptr, "ID_CAC_SKATE_GESTURE_DESC", -1, f_none, "category", 0, 0, 0}, // 52
    {"ID_CAC_EDIT_POSTURE", "ID_CAC_EDIT_POSTURE_DESC", -1, f_none, "selector", 0, 0, 0}, // 53
    {"ID_CAC_EDIT_STYLE", "ID_CAC_EDIT_STYLE_DESC", -1, f_none, "selector", 0, 0, 0}, // 54
    {"ID_CAC_EDIT_STANCE", "ID_CAC_EDIT_STANCE_DESC", -1, f_none, "selector", 0, 0, 0}, // 55
    {"ID_CAC_CHOOSE_GENDER_TITLE", nullptr, -1, f_none, "", 0, 0, 0}, // 56
    {"ID_CAC_SKIN_TITLE", nullptr, 18, f_none, "", 0, 0xF38EB853CA514409ull, 0xAD454A0ECD0E2EDFull}, // 57
    {"ID_CAC_BODY_SHAPE_TITLE", nullptr, 19, f_none, "", 0, 0xF38EB853CA514409ull, 0xAD454A0ECD0E2EDFull}, // 58
    {"ID_CAC_HAIR_TITLE", nullptr, 20, f_none, "", 0, 0x379CADECE541E342ull, 0xAD454A0ECD0E2EDFull}, // 59
    {"ID_CAC_FACIAL_HAIR_TITLE", nullptr, 21, f_none, "", 0, 0x379CADECE541E342ull, 0xAD454A0ECD0E2EDFull}, // 60
    {"ID_CAC_FACE_MODIFICATION_TITLE", nullptr, 22, f_none, "", 0, 0x379CADECE541E342ull, 0xAD454A0ECD0E2EDFull}, // 61
    {"ID_CAC_SKIN_COLOUR_TITLE", nullptr, -1, f_none, "color", 0, 0, 0}, // 62
    {"ID_CAC_SKIN_TONE", nullptr, -1, f_none, "selector", 0, 0, 0}, // 63
    {"ID_CAC_BODY_SHAPE_SIZE", nullptr, -1, f_none, "morph", 0xEB261B591CB399D8ull, 0, 0}, // 64
    {"ID_CAC_HAIR_STYLE", nullptr, -1, f_none, "selector", 0, 0, 0}, // 65
    {"ID_CAC_HAIR_COLOUR", nullptr, -1, f_none, "color", 0, 0, 0}, // 66
    {"ID_CAC_FACIAL_HAIR_STYLE", nullptr, -1, f_none, "selector", 0, 0, 0}, // 67
    {"ID_CAC_FACIAL_HAIR_COLOUR", nullptr, -1, f_none, "color", 0, 0, 0}, // 68
    {"ID_CAC_EYES_TITLE", nullptr, 23, f_none, "", 0, 0x71124C3F5ACE75ADull, 0xAD454A0ECD0E2EDFull}, // 69
    {"ID_CAC_BROW_TITLE", nullptr, 24, f_none, "", 0, 0xDA7607873F42D5B9ull, 0xAD454A0ECD0E2EDFull}, // 70
    {"ID_CAC_NOSE_TITLE", nullptr, 25, f_none, "", 0, 0x7881F8CC4470218Cull, 0xAD454A0ECD0E2EDFull}, // 71
    {"ID_CAC_JAW_TITLE", nullptr, 26, f_none, "", 0, 0x0409DAAEC282E767ull, 0xAD454A0ECD0E2EDFull}, // 72
    {"ID_CAC_MOUTH_TITLE", nullptr, 27, f_none, "", 0, 0xAC1A6F462418A291ull, 0xAD454A0ECD0E2EDFull}, // 73
    {"ID_CAC_CHIN_TITLE", nullptr, 28, f_none, "", 0, 0xDD27EEB60DD0C9E0ull, 0xAD454A0ECD0E2EDFull}, // 74
    {"ID_CAC_PRESETS_TITLE", nullptr, 29, f_none, "", 0, 0x379CADECE541E342ull, 0xAD454A0ECD0E2EDFull}, // 75
    {"ID_CAC_EYES_COLOUR", nullptr, -1, f_none, "color", 0, 0, 0}, // 76
    {"ID_CAC_EYES_ROTATION", nullptr, -1, f_none, "morph", 0x04DD8C79ABFFA7E4ull, 0, 0}, // 77
    {"ID_CAC_EYES_WIDTH", nullptr, -1, f_none, "morph", 0x2219FCFA4A03AEE0ull, 0, 0}, // 78
    {"ID_CAC_EYES_HEIGHT", nullptr, -1, f_none, "morph", 0xC542298DAACD5888ull, 0, 0}, // 79
    {"ID_CAC_BROW_STYLE", nullptr, -1, f_none, "selector", 0, 0, 0}, // 80
    {"ID_CAC_BROW_PROFILE", nullptr, -1, f_none, "morph", 0xF98CEABC198C62FCull, 0, 0}, // 81
    {"ID_CAC_BROW_ROTATION", nullptr, -1, f_none, "morph", 0xB57F05BE07FE4BECull, 0, 0}, // 82
    {"ID_CAC_BROW_HEIGHT", nullptr, -1, f_none, "morph", 0x3EA0786699FA47D2ull, 0, 0}, // 83
    {"ID_CAC_NOSE_LENGTH", nullptr, -1, f_none, "morph", 0xA18A0D3B5DDBEAA6ull, 0, 0}, // 84
    {"ID_CAC_NOSE_WIDTH", nullptr, -1, f_none, "morph", 0x9393F61835060D99ull, 0, 0}, // 85
    {"ID_CAC_NOSE_HEIGHT", nullptr, -1, f_none, "morph", 0x54A62EF0F179231Full, 0, 0}, // 86
    {"ID_CAC_NOSE_CURVE", nullptr, -1, f_none, "morph", 0x7FDCD81E277766F5ull, 0, 0}, // 87
    {"ID_CAC_JAW_DEFINITION", nullptr, -1, f_none, "morph", 0x8B6347F8E0E5D70Eull, 0, 0}, // 88
    {"ID_CAC_JAW_ROUNDNESS", nullptr, -1, f_none, "morph", 0xAB558F0AA25F1C50ull, 0, 0}, // 89
    {"ID_CAC_MOUTH_WIDTH", nullptr, -1, f_none, "morph", 0xAFF9F08EE224E379ull, 0, 0}, // 90
    {"ID_CAC_MOUTH_HEIGHT", nullptr, -1, f_none, "morph", 0x2AA1BB01BA4DF6ACull, 0, 0}, // 91
    {"ID_CAC_MOUTH_FULLNESS", nullptr, -1, f_none, "morph", 0xE7761F83976A58A3ull, 0, 0}, // 92
    {"ID_CAC_MOUTH_SMILE", nullptr, -1, f_none, "morph", 0x4B46E3462A471296ull, 0, 0}, // 93
    {"ID_CAC_CHIN_LENGTH", nullptr, -1, f_none, "morph", 0x547DBF71B9128764ull, 0, 0}, // 94
    {nullptr, nullptr, -1, f_none, "category", 0, 0, 0}, // 95
    {"ID_CAC_MORPHING_UNDO", nullptr, -1, f_none, "option", 0, 0, 0}, // 96
    {"ID_CAC_MORPHING_UNDO", nullptr, -1, f_none, "option", 0, 0, 0}, // 97
    {"ID_CAC_WEARSTYLES_COLOUR", nullptr, -1, f_none, "color", 0, 0, 0}, // 98
    {"ID_CAC_WEARSTYLES_STYLE", nullptr, -1, f_none, "category", 0, 0, 0}, // 99
    {"ID_CAC_ADD_GRAPHIC", nullptr, 33, f_none, "option", 0, 0x59E2897F3EBC4957ull, 0xAD454A0ECD0E2EDFull}, // 100
    {"ID_CAC_BRANDGRAPHICS_TITLE", nullptr, 13, f_none, "option", 0, 0, 0}, // 101
    {"ID_CAC_TEAMGRAPHICS_TITLE", nullptr, 14, f_none, "option", 0, 0, 0}, // 102
    {"ID_CAC_ADD_GRAPHIC", nullptr, 12, f_none, "option", 0, 0x59E2897F3EBC4957ull, 0xAD454A0ECD0E2EDFull}, // 103
    {"ID_CAC_REMOVE_GRAPHIC", nullptr, -1, f_none, "option", 0, 0, 0}, // 104
    {"ID_CAC_FILTER_ALL", nullptr, -1, f_all, "", 0, 0, 0}, // 105
    {"ID_CAC_FILTER_NEW", nullptr, -1, f_new, "", 0, 0, 0}, // 106
    {"ID_CAC_FILTER_OWNED", nullptr, -1, f_owned, "", 0, 0, 0}, // 107
    {"ID_CAC_FILTER_BRANDS", nullptr, 32, f_brands, "", 0, 0, 0}, // 108
    {"ID_CAC_FILTER_LOCKED", nullptr, -1, f_locked, "", 0, 0, 0}, // 109
    {"ID_CAC_FILTER_DLC", nullptr, -1, f_dlc, "", 0, 0, 0}, // 110
    {"ID_CAC_CUSTOMGRAPHIC_SHIRT_FRONT", nullptr, -1, f_none, "option", 0, 0, 0}, // 111
    {"ID_CAC_CUSTOMGRAPHIC_SHIRT_BACK", nullptr, -1, f_none, "option", 0, 0, 0}, // 112
    {"ID_CAC_CUSTOMGRAPHIC_SHIRT_LEFTARM", nullptr, -1, f_none, "option", 0, 0, 0}, // 113
    {"ID_CAC_CUSTOMGRAPHIC_SHIRT_RIGHTARM", nullptr, -1, f_none, "option", 0, 0, 0}, // 114
};
constexpr int kOptionCount = static_cast<int>(std::size(kOptions));
struct MenuDef { const char* name; const char* title; int layout, shop, a_text, b_type; std::vector<int> options; };
// Menu records (0x8302FA10 + 48 m: name, title, movie SetState, shop, ButtonHelpTextA type, B type) and their option
// lists (0x83026778; the dynamic lists are rebuilt by SetScreenState).
const std::array<MenuDef, 37> kMenus{{
    {"Shops", "ID_CAC_SHOPS_TITLE", 0, 0, 1, 2, {1, 0}},
    {"Slappys", "ID_CAC_MAINMENU_TITLE", 0, 1, 1, 2, {4, 5, 6, 7, 8, 9, 10, 11, 12, 2, 3}},
    {"Accessories", "ID_CAC_ACCESSORIES_TITLE", 0, 1, 1, 2, {13, 14, 43, 44}},
    {"Skateboards", "ID_CAC_SKATEBOARDS_TITLE", 0, 1, 1, 2, {15, 16, 17}},
    {"TattooUpperRegions", "ID_CAC_UPPER_BODY_TATTOO", 0, 2, 1, 2, {27, 28, 29, 30}},
    {"TattooLowerRegions", "ID_CAC_LOWER_BODY_TATTOO", 0, 2, 1, 2, {31, 32}},
    {"TattooCategories", "ID_CAC_TATTOOS_TITLE", 0, 2, 1, 0, {}},
    {"TattooUpperAdjust", "ID_CAC_GRAPHIC_ADJUST", 5, 2, 2, 3, {}},
    {"TattooLowerAdjust", "ID_CAC_GRAPHIC_ADJUST", 5, 2, 2, 3, {}},
    {"Piercings", "ID_CAC_PIERCINGS_TITLE", 0, 1, 1, 2, {35, 36, 37, 38, 39, 40, 41, 42}},
    {"PartThumbnails", "ID_CAC_THUMBNAILS_TITLE", 1, 1, 2, 2, {}},
    {"TattooThumbnails", "ID_CAC_THUMBNAILS_TITLE", 6, 1, 1, 2, {}},
    {"GraphicCategories", "ID_CAC_GRAPHICS_TITLE", 0, 1, 1, 0, {101, 102}},
    {"BrandGraphicThumbnails", "ID_CAC_THUMBNAILS_TITLE", 6, 1, 1, 2, {}},
    {"TeamGraphicThumbnails", "ID_CAC_THUMBNAILS_TITLE", 6, 1, 1, 2, {}},
    {"EditSkaterMain", "ID_CAC_EDITSKATER_TITLE", 3, 0, 1, 1, {0, 1, 46, 47, 48}},
    {"EditSkaterStyle", "ID_CAC_SKATE_STYLE_TITLE", 2, 0, 2, 0, {49, 50, 51, 52, 55, 54, 53}},
    {"BackAlleyPete", "ID_CAC_BODY_MODIFICATION_TITLE", 0, 2, 1, 2, {56, 57, 59, 58, 75, 61, 60, 19, 20}},
    {"Skin", "ID_CAC_SKIN_TITLE", 3, 2, 2, 0, {62, 96}},
    {"BodyShape", "ID_CAC_BODY_SHAPE_TITLE", 3, 2, 2, 0, {64, 97}},
    {"Hair", "ID_CAC_HAIR_TITLE", 3, 2, 2, 0, {65, 66, 96}},
    {"FacialHair", "ID_CAC_FACIAL_HAIR_TITLE", 3, 2, 2, 0, {67, 96}},
    {"FaceMod", "ID_CAC_FACE_MODIFICATION_TITLE", 0, 2, 2, 2, {69, 70, 71, 72, 73, 74}},
    {"Eyes", "ID_CAC_EYES_TITLE", 3, 2, 2, 0, {76, 77, 78, 79, 96}},
    {"Brow", "ID_CAC_BROW_TITLE", 3, 2, 2, 0, {80, 81, 82, 83, 96}},
    {"Nose", "ID_CAC_NOSE_TITLE", 3, 2, 2, 0, {84, 85, 86, 87, 96}},
    {"Jaw", "ID_CAC_JAW_TITLE", 3, 2, 2, 0, {88, 89, 96}},
    {"Mouth", "ID_CAC_MOUTH_TITLE", 3, 2, 2, 0, {90, 92, 93, 96}},
    {"Chin", "ID_CAC_CHIN_TITLE", 3, 2, 2, 0, {94, 96}},
    {"Presets", "ID_CAC_PRESETS_TITLE", 3, 2, 2, 0, {95}},
    {"WearStyles", "ID_CAC_WEAR_STYLES_TITLE", 3, 1, 2, 0, {98, 99}},
    {"Filters", "ID_CAC_FILTERS_TITLE", 0, 1, 1, 2, {}},
    {"BrandFilters", "ID_CAC_BRAND_FILTERS_TITLE", 0, 1, 1, 2, {}},
    {"ShirtGraphicLocation", "ID_CAC_SHIRT_GRAPHIC_LOCATION", 0, 1, 1, 0, {111, 112, 113, 114}},
    {"ShirtGraphicAdjust", "ID_CAC_GRAPHIC_ADJUST", 4, 1, 2, 3, {}},
    {"BoardGraphicAdjust", "ID_CAC_GRAPHIC_ADJUST", 4, 1, 2, 3, {}},
    {"HatGraphicAdjust", "ID_CAC_GRAPHIC_ADJUST", 4, 1, 2, 3, {}},
}};
enum MenuId : int {
    m_shops, m_slappys, m_accessories, m_skateboards, m_tattoo_upper, m_tattoo_lower, m_tattoo_categories, m_tattoo_upper_adjust,
    m_tattoo_lower_adjust, m_piercings, m_part_thumbs, m_tattoo_thumbs, m_graphic_categories, m_brand_graphics, m_team_graphics,
    m_main, m_style, m_body_mods, m_skin, m_body_shape, m_hair, m_facial_hair, m_face_mod, m_eyes, m_brow, m_nose, m_jaw, m_mouth,
    m_chin, m_presets, m_wear_styles, m_filters, m_brand_filters, m_shirt_location, m_shirt_adjust, m_board_adjust, m_hat_adjust};
constexpr std::uint64_t kStanding = 0xAD454A0ECD0E2EDFull; // cac_camera / cac_body "standing"
constexpr int kRemove = -2;                                 // the remove entry of a part list (FrontEndState_CaC+6788)

// The unlocks UpdatePartsList hides until granted, built per list as the filters' Init does (only names the part database holds:
// CACDBStringContainer::GetIndex != 0xFFFF): Special Filter 0x825F33A0 over the names at 0x8302676C (cac_throwback_pack_inventory,
// cac_dlc_first_gear_pack_inventory; hidden unless granted as CLOTHING_SPONSOR or CLOTHING_UNLOCK) and Hidden When Locked
// 0x825F35A8 over cac_hidden_unlocks "default" (its CLOTHING_UNLOCK list Hash_398276A6376495EE, empty in the data, and its
// CLOTHING_SPONSOR list Hash_055CE908E1279D2D: cac_promo_drpepper1, cac_promo_ps3_invite; hidden unless granted in that
// category). CasSession::unlocked grants the PORT POLICY code-gated ones (cas_unlock_policy.hpp), so only the first two stay hidden.
std::vector<std::uint16_t> hidden_unlocks(const CasSession& s) {
    std::vector<std::uint16_t> out;
    const auto hide = [&](const std::string& name, bool granted) {
        const auto id = s.parts.index(name);
        if (id != cac::missing16 && !granted) out.push_back(id);
    };
    for (const std::string name : {"cac_throwback_pack_inventory", "cac_dlc_first_gear_pack_inventory"})
        hide(name, s.unlocked(unlock_clothing_sponsor, name) || s.unlocked(unlock_clothing, name));
    if (const auto* c = s.attrib.find("cac_hidden_unlocks", "default"))
        for (const auto& [field, category] : {std::pair{"Hash_398276A6376495EE", unlock_clothing}, std::pair{"Hash_055CE908E1279D2D", unlock_clothing_sponsor}}) {
            std::istringstream refs(s.attrib.field(*c, field));
            for (std::string ref; std::getline(refs, ref, '|');) { // class:key:name
                const auto name = ref.substr(ref.rfind(':') + 1);
                if (!name.empty()) hide(name, s.unlocked(category, name));
            }
        }
    return out;
}
std::string halify(std::string s) { // HALUtils::HALifyString
    for (auto& c : s) c = c == ' ' ? '_' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
std::string lower(std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }
float field_float(const AttribDb& db, const Collection& c, std::string_view name, float fallback = 0.f) {
    const auto v = db.field(c, name);
    return v.empty() ? fallback : static_cast<float>(std::atof(v.c_str()));
}
std::array<float, 4> field_vec(const AttribDb& db, const Collection& c, std::string_view name) {
    std::array<float, 4> out{};
    std::istringstream in(db.field(c, name));
    std::string part;
    for (std::size_t i = 0; i < 4 && std::getline(in, part, ','); ++i) out[i] = static_cast<float>(std::atof(part.c_str()));
    return out;
}
// cac_morph_params fields (zone, target order, target, range) by their hashes.
constexpr std::string_view kMorphZone = "Hash_3D15CA957C745188", kMorphTarget = "Hash_AAC0F30B119BD14F", kMorphMin = "Hash_0279ED3135F03661",
                           kMorphMax = "Hash_7680C10C0F43EB3E", kMorphDefault = "Hash_49E3727FEB2F6475",
                           kMorphChannel = "Hash_0D381DFA82C751E1"; // +4: the blend channel (weight index) of the target
// cac_colour fields: swatch RGBA, base RGB, highlight RGB, value string, sort order.
constexpr std::string_view kColourSwatch = "Hash_7827ED970A88B70C", kColourBase = "Hash_97462E6ABC78A423", kColourHighlight = "Hash_BC3B0D9B2DB64358",
                           kColourValue = "Hash_AB0E65FA2F485ED8", kColourOrder = "Hash_9C2DC17266699DD9";
// cac_colour_zone fields: COLOURIZED_SLOT, the colour family's parent, the zone's default colour.
constexpr std::string_view kZoneSlot = "Hash_97220B633B540525", kZoneDefault = "Hash_9EE25A772ECA5BD4", kZoneColour = "Hash_74DF44D2C52AFC68";
// Stamps (research/CREATE_A_SKATER.md "Stamps"; tables read from the image). Zone slots 0 shirt, 1 upper tattoo, 2 lower
// tattoo, 3 board, 4 hat: the region of each location (0x83044438 / 68 / 98 / C8 / F8), the region defaults {Rotate, Scale,
// TranslateX, TranslateY} for [male, female] (0x830442B8), the camera / body presentation key per location (0x83044528.. /
// 0x830445C8..), and the "no placement" sentinel the code writes.
constexpr int kStampRegion[5][4] = {{0, 4, 6, 9}, {1, 5, 7, 10}, {8, 11, -1, -1}, {2, -1, -1, -1}, {3, -1, -1, -1}};
constexpr std::array<float, 4> kStampDefault[12][2] = {
    {{0.f, 5.f, .25f, .25f}, {0.f, 5.f, .25f, .25f}},         {{0.f, 5.f, .25f, .25f}, {0.f, 5.f, .25f, .21f}},
    {{1.571f, 7.f, .25f, .25f}, {1.571f, 7.f, .25f, .25f}},   {{0.f, 5.f, .25f, .32f}, {0.f, 5.f, .25f, .32f}},
    {{0.f, 5.f, -.25f, .25f}, {0.f, 5.f, -.25f, .25f}},       {{0.f, 5.f, -.25f, .3f}, {0.f, 5.f, -.25f, .1f}},
    {{0.f, 7.f, .25f, -.15f}, {0.f, 7.f, .25f, -.15f}},       {{0.f, 7.f, .234f, -.15f}, {0.f, 7.f, .25f, -.15f}},
    {{0.f, 10.f, .17f, -.35f}, {0.f, 10.f, .19f, -.35f}},     {{0.f, 7.f, -.234f, -.15f}, {0.f, 7.f, -.25f, -.15f}},
    {{0.f, 7.f, -.25f, -.15f}, {0.f, 7.f, -.25f, -.15f}},     {{0.f, 10.f, -.17f, -.35f}, {0.f, 10.f, -.19f, -.35f}}};
constexpr std::uint64_t kStampCamera[5][4] = {
    {0x496CC99E42AD2C2Full, 0x3F111150D2AFE8B5ull, 0x4EC0B69C787D6BDAull, 0xA47411BBF4FCB5D5ull},
    {0x94ADE31AD9BCCBABull, 0x99D608AFAD331C62ull, 0xBB4783E9DB0E4647ull, 0x387F458990473B6Bull},
    {0xC8946ECFD41E5776ull, 0xB115E4069E2C5B1Eull, 0, 0}, {0xA9A4A1C434A3E055ull, 0, 0, 0}, {0x256799DCA03F926Dull, 0, 0, 0}};
constexpr std::uint64_t kStampBody[5][4] = {
    {0x4A663E264EABE260ull, 0xA3D6441668F00463ull, 0xBED40F6AC6664346ull, 0x862562BC11BB028Cull},
    {0x4A663E264EABE260ull, 0xA3D6441668F00463ull, 0xBED40F6AC6664346ull, 0x862562BC11BB028Cull},
    {0xDFAC4B4514810678ull, 0x8C38F0625AB9DFE7ull, 0, 0}, {0x4A663E264EABE260ull, 0, 0, 0}, {0x4A663E264EABE260ull, 0, 0, 0}};
constexpr std::array<float, 4> kNoPlacement{0.f, 1.f, -1.f, -1.f};
// stamp key (0 hat, 1 shirt, 2 board, 3 upper tattoo, 4 lower tattoo) <-> zone slot / the stamped part's slot (0x82545BE8)
constexpr int kKeyZone[5] = {4, 0, 3, 1, 2};
int stamp_key_of_slot(int slot) { return slot == hat ? 0 : slot == outer_torso ? 1 : slot == skate_board ? 2 : slot == arm ? 3 : slot == leg ? 4 : -1; }
} // namespace

// ======================================================================== CASAssembler (research/CREATE_A_SKATER.md "Assembler")
namespace {
using Player = std::array<int, slot_count>; // CASPartContainer: a part per PARTSLOT, -1 = kInvalidPartID
struct Assembler {
    const PartDb& db;
    const Part* part(int i) const { return i >= 0 ? &db.parts[static_cast<std::size_t>(i)] : nullptr; }
    std::uint16_t id(std::string_view t) const { return db.index(t); }
    // GetRostralID 0x82DDCA28: the last head that matches (no break)
    int find_rostral(std::uint16_t gender_id, std::uint16_t tone, std::uint16_t hl_style, std::uint16_t hl_colour, std::uint16_t facial, std::uint16_t brow, bool ignore_hairline) const {
        int out = -1;
        for (const int i : db.by_slot[rostral]) {
            const auto& p = db.parts[static_cast<std::size_t>(i)];
            bool ok = p.fields[gender] == gender_id && p.fields[skin_tone] == tone;
            if (!ignore_hairline) ok = ok && p.fields[hairline_shadow_style] == hl_style && p.fields[hairline_shadow_colour] == hl_colour;
            if (ok && p.fields[facial_hair_style] == facial && p.fields[eyebrow_style] == brow) out = i;
        }
        return out;
    }
    // GetArmPartForTorso 0x82DDCBA0
    int arm_for_torso(const Part* torso, std::uint16_t tone, std::uint16_t normal) const {
        if (!torso || torso->fields[arm_model_required] == missing16) return -1;
        for (const int i : db.by_slot[arm]) {
            const auto& p = db.parts[static_cast<std::size_t>(i)];
            if (p.fields[gender] == torso->fields[gender] && p.fields[arm_model_type] == torso->fields[arm_model_required] && p.fields[skin_tone] == tone && p.fields[skin_normal] == normal) return i;
        }
        return -1;
    }
    // GetAlternateSkinColourPartID 0x82DDBE88
    int alternate_skin(int skin, std::uint16_t tone, std::uint16_t normal) const {
        const Part* p = part(skin);
        if (!p) return skin;
        if (p->slot == rostral) {
            const int r = find_rostral(p->fields[gender], tone, p->fields[hairline_shadow_style], p->fields[hairline_shadow_colour], p->fields[facial_hair_style], p->fields[eyebrow_style], false);
            return r < 0 ? skin : r;
        }
        if (p->slot == arm || p->slot == leg || (p->slot == outer_torso && p->flag(is_skinned))) {
            int out = skin;
            for (const int i : db.by_slot[static_cast<std::size_t>(p->slot)]) { // the last match wins
                const auto& c = db.parts[static_cast<std::size_t>(i)];
                if (c.model == p->model && c.fields[gender] == p->fields[gender] && c.fields[skin_tone] == tone && c.fields[skin_normal] == normal) out = i;
            }
            return out;
        }
        return skin;
    }
    // GetDefaultPartID 0x82DDBBB8
    int default_part(int slot, bool male) const {
        for (const int i : db.by_slot[static_cast<std::size_t>(slot)]) {
            const auto& p = db.parts[static_cast<std::size_t>(i)];
            const auto g = db.gender(p);
            if (!(g == (male ? PartDb::male : PartDb::female) || g == PartDb::unisex) || !p.flag(is_default)) continue;
            if (db.wear_style_group(p) == missing16) return i;
            for (const int q : db.wear_style_parts(p)) if (db.parts[static_cast<std::size_t>(q)].flag(is_default_wear_style)) return q;
            return i;
        }
        return -1;
    }
    // GetHairModelByStyle 0x82DDC250: the first hair part as the fallback
    int hair_by_style(std::uint16_t style, std::uint16_t gender_id, std::uint16_t model_type) const {
        if (model_type == id("none")) return -1;
        for (const int i : db.by_slot[hair]) {
            const auto& p = db.parts[static_cast<std::size_t>(i)];
            if (p.fields[hair_style] == style && p.fields[hair_model_type] == model_type && p.fields[gender] == gender_id) return i;
        }
        return db.by_slot[hair].empty() ? -1 : db.by_slot[hair].front();
    }
    bool hat_hair(const Part* p) const { return p && p->slot == hair && p->fields[hair_model_type] == id("hat"); } // IsHatHair 0x82DDC8C0
    // GetInGamePart 0x82DDBAD0 / GetDisplayOnlyPart 0x82DDC350
    int game_twin(int i, bool in_game) const {
        const Part* p = part(i);
        if (!p || p->flag(is_used_in_game) == in_game) return i;
        for (const int c : db.by_slot[static_cast<std::size_t>(p->slot)]) {
            const auto& q = db.parts[static_cast<std::size_t>(c)];
            if (q.fields[model_name] == p->fields[model_name] && q.fields[material_variant_name] == p->fields[alternate_material_name]) return c;
        }
        return i;
    }
    // GetLegForPants 0x82DDCCB8
    int leg_for_pants(const Part& pants_part, const Part* sock_part, std::uint16_t tone) const {
        const auto req = pants_part.fields[leg_model_required];
        if (req == missing16) return -1;
        for (const int i : db.by_slot[leg]) {
            const auto& p = db.parts[static_cast<std::size_t>(i)];
            const bool sock_ok = sock_part ? p.fields[requires_sock_style] == sock_part->fields[sock_style]
                                           : (p.fields[requires_sock_style] == id("none") || p.fields[requires_sock_style] == missing16);
            if (p.fields[gender] == pants_part.fields[gender] && p.fields[leg_model_type] == req && sock_ok && p.fields[skin_tone] == tone) return i;
        }
        if (req == id("legs_tight") && sock_part)
            for (const int i : db.by_slot[leg]) {
                const auto& p = db.parts[static_cast<std::size_t>(i)];
                if (p.fields[gender] == id("unisex") && p.fields[leg_model_type] == req && p.fields[requires_sock_style] == id("tiny")) return i;
            }
        return -1;
    }
    // GetSockForLeg 0x82DDCF10
    int sock_for_leg(const Part* leg_part, const Part* sock_part, bool& remove_leg) const {
        remove_leg = false;
        if (!leg_part || !sock_part || leg_part->fields[requires_sock_style] == missing16) return -1;
        const auto need = leg_part->fields[requires_sock_style];
        int r = sock_part->fields[sock_style] == need ? sock_part->index : -1;
        if (r < 0)
            for (const int i : db.by_slot[sock]) if (db.parts[static_cast<std::size_t>(i)].fields[sock_style] == need) { r = i; break; }
        if (r < 0) return -1;
        remove_leg = db.parts[static_cast<std::size_t>(r)].fields[sock_style] == id("tiny");
        return r;
    }
    // GetOuterTorsoRequired 0x82540AE0 / GetInnerTorsoRequired 0x82540BF8
    const Part* outer_required(const Part* outer, const Part* inner) const {
        if (outer || !inner) return outer;
        if (inner->slot == inner_torso) {
            const auto want_model = inner->fields[outer_torso_model];
            const auto want_mat = inner->fields[outer_torso_material] != missing16 ? inner->fields[outer_torso_material] : inner->fields[material_variant_name];
            for (const int i : db.by_slot[outer_torso]) {
                const auto& p = db.parts[static_cast<std::size_t>(i)];
                if (p.fields[model_name] == want_model && p.fields[material_variant_name] == want_mat) return &p;
            }
        }
        return part(default_part(outer_torso, db.gender(*inner) == PartDb::male));
    }
    const Part* inner_required(const Part* outer, const Part* inner) const {
        if (!outer) return nullptr;
        const auto need = outer->fields[inner_cut_type_required];
        if (need == missing16) return nullptr;
        if (!inner) inner = part(default_part(inner_torso, db.gender(*outer) == PartDb::male));
        if (!inner) return nullptr;
        if (inner->fields[inner_cut_type] == need) return inner;
        for (const int i : db.by_slot[inner_torso]) {
            const auto& p = db.parts[static_cast<std::size_t>(i)];
            if (p.material == inner->material && p.fields[inner_cut_type] == need) return &p;
        }
        return nullptr;
    }
    // Correct 0x8253F648: the outfit the character loads from the record
    void correct(Player& pl, Record& rec, std::uint16_t hair_colour, std::uint16_t tone, bool going_into_game) const {
        const auto normal = id(rec.body.empty() ? "average" : rec.body);
        // hair needed: 0 none, 1 hat hair, 2 full
        int hair_needed = 2;
        if (const Part* h = part(pl[hat])) {
            const auto req = h->fields[requires_hair_model_type];
            hair_needed = req == id("full") ? 2 : req != id("none") ? 1 : 0;
        }
        { // CorrectHair 0x82540538
            const Part* cur = part(pl[hair]);
            pl[hair] = -1;
            if (hair_needed == 1 && cur && !hat_hair(cur)) {
                const Part* h = part(pl[hat]);
                const auto model = h && h->slot == hat ? h->fields[requires_hair_model_type] : id("none");
                cur = part(hair_by_style(cur->fields[hair_style], cur->fields[gender], model));
            } else if (hair_needed == 2 && cur && hat_hair(cur)) {
                cur = part(hair_by_style(cur->fields[hair_style], cur->fields[gender], id("full")));
            } else if (hair_needed == 0) cur = nullptr;
            if (cur) pl[hair] = cur->index;
        }
        if (const Part* r = part(pl[rostral])) { // CorrectRostral 0x825406E0
            const Part* h = part(pl[hair]);
            const auto hl_style = h ? h->fields[requires_hairline_shadow_style] : id("0");
            const bool ignore = r->fields[gender] == id("female") && !h;
            const int n = find_rostral(r->fields[gender], tone, hl_style, hair_colour, r->fields[facial_hair_style], r->fields[eyebrow_style], ignore);
            if (n >= 0) pl[rostral] = n;
        }
        { // CorrectTorso 0x82540828
            const Part* o = outer_required(part(pl[outer_torso]), part(pl[inner_torso]));
            const Part* in = inner_required(o, part(pl[inner_torso]));
            int a = arm_for_torso(in, tone, normal);
            if (a < 0) a = arm_for_torso(o, tone, normal);
            pl[outer_torso] = pl[inner_torso] = pl[arm] = -1;
            if (o) { if (o->flag(is_skinned)) if (const int alt = alternate_skin(o->index, tone, normal); alt >= 0) o = part(alt); pl[outer_torso] = o->index; }
            if (in) { if (in->flag(is_skinned)) if (const int alt = alternate_skin(in->index, tone, normal); alt >= 0) in = part(alt); pl[inner_torso] = in->index; }
            if (a >= 0) pl[arm] = a;
        }
        if (pl[jewellery] >= 0) { // necklace (0x82540430)
            const Part *in = part(pl[inner_torso]), *o = part(pl[outer_torso]);
            if ((in && in->flag(is_necklace_removed)) || (o && o->flag(is_necklace_removed))) pl[jewellery] = -1;
        }
        if (pl[wrist_item] >= 0) if (const Part* a = part(pl[arm]); a && a->fields[supports_wrist_item] != id("yes")) pl[wrist_item] = -1;
        { // legs from the pants (0x82DDCCB8)
            const Part *pa = part(pl[pants]), *so = part(pl[sock]);
            pl[leg] = -1;
            if (pa && pa->fields[leg_model_required] != missing16) pl[leg] = leg_for_pants(*pa, so, tone);
        }
        { // socks against the legs (0x82540D28)
            const Part *l = part(pl[leg]), *so = part(pl[sock]);
            if (l && so) {
                bool remove_leg = false;
                const int r = sock_for_leg(l, so, remove_leg);
                if (r < 0) pl[sock] = -1;
                else { pl[sock] = r; if (remove_leg) pl[leg] = -1; }
            } else if (!l && so) pl[sock] = -1;
        }
        pl[feet] = game_twin(pl[feet], going_into_game);
        pl[skate_board] = game_twin(pl[skate_board], going_into_game); // CorrectSkateboard 0x82540E20 (trucks untouched)
        pl[skate_wheel] = game_twin(pl[skate_wheel], going_into_game);
        for (int slot = 0; slot < slot_count; ++slot) { // CorrectRemovals 0x8253FD40
            const Part* p = part(pl[static_cast<std::size_t>(slot)]);
            if (!p || p->fields[requires_removal_of_components] == missing16) continue;
            std::istringstream tokens(db.string(p->fields[requires_removal_of_components]));
            for (std::string t; std::getline(tokens, t, ',');) {
                const auto at = std::find(kSlotNames.begin(), kSlotNames.end(), t);
                if (at != kSlotNames.end()) pl[static_cast<std::size_t>(at - kSlotNames.begin())] = -1;
            }
        }
        rec.installed[arm] = pl[arm]; rec.installed[leg] = pl[leg]; rec.installed[rostral] = pl[rostral]; // CorrectColours 0x8253FFA8
    }
};
bool nullable_slot(int slot) { // CASAssembler::IsNullablePartSlot 0x82541008
    switch (slot) {
    case hair: case torso: case accessory: case organ: case misc: case beard: case underwear: case sock: case hat: case glasses: case wrist_item:
    case inner_torso: case piercings: case jewellery: return true;
    default: return false;
    }
}
// The part a COLOURIZED_SLOT colours, -1 none: CASAssembler::CorrectColours 0x8253FFA8 (the record's apply-to parts, which the
// recipe's rgb blocks carry) and CorrectHair's SetCustomColourApplyToPartID(HAIR). Skin (2..5) always tints the head, arms and
// legs, and a bare (IsSkinned) torso; hat / top / socks / pants only when the part IsColourizable. Eye (6) and board (11)
// colours pick parts instead (CasSession::set_colour); eyebrow (7) and facial hair (8) colours tint no part.
int colour_target(const PartDb& db, const Player& pl, int colour_slot) {
    const auto part = [&](int slot) -> const Part* {
        const int i = pl[static_cast<std::size_t>(slot)];
        return i < 0 ? nullptr : &db.parts[static_cast<std::size_t>(i)];
    };
    const auto flagged = [&](int slot, Flag f) { const Part* p = part(slot); return p && p->flag(f); };
    switch (colour_slot) {
    case 0: return flagged(hat, is_colourizable) ? hat : -1;
    case 1: return part(hair) ? hair : -1;
    case 2: return part(rostral) ? rostral : -1;
    case 3: return part(arm) ? arm : -1;
    case 4: return part(leg) ? leg : -1;
    case 5: return flagged(outer_torso, is_skinned) ? outer_torso : flagged(inner_torso, is_skinned) ? inner_torso : -1;
    case 9: return flagged(outer_torso, is_colourizable) && !flagged(outer_torso, is_skinned) ? outer_torso : -1;
    case 10: return flagged(sock, is_colourizable) ? sock : -1;
    case 12: return flagged(pants, is_colourizable) ? pants : -1;
    default: return -1;
    }
}
// CASSimManager::GetColourForZone 0x825388B8: the record's colour for the zone, else CASColourHelper::GetDefaultColourForZone.
const Collection* zone_colour(const AttribDb& attrib, const Record& r, int zone) {
    std::string name = r.colours[static_cast<std::size_t>(zone)];
    if (name.empty())
        for (const auto* z : attrib.of_class("cac_colour_zone"))
            if (std::atoi(attrib.field(*z, kZoneSlot).c_str()) == zone) {
                const auto d = attrib.field(*z, kZoneColour);
                if (const auto colon = d.rfind(':'); colon != std::string::npos) name = d.substr(colon + 1);
            }
    return name.empty() ? nullptr : attrib.find("cac_colour", name);
}
} // namespace

const std::array<CasSession::Gesture, 37>& CasSession::gestures() {
    static const std::array<Gesture, 37> table{{
        {"ID_GESTURE_AIRGUITAR", 0xBCACFFAA652FAC9Bull, "airguitar"}, {"ID_GESTURE_AIRPLANE", 0xB4689C41B8329176ull, "airplane"},
        {"ID_GESTURE_BOXING", 0x55C88E3F1634398Full, "boxing"}, {"ID_GESTURE_BRUCE", 0x6D66EA0B63A7440Eull, "bruce"},
        {"ID_GESTURE_CHECKTIME", 0xD823630C21BBFC7Dull, "checktime"}, {"ID_GESTURE_DEVIL", 0xD5DEF8F55620FB08ull, "devil"},
        {"ID_GESTURE_DOUBLE_GUN", 0xAD17A9A2283DD9CAull, "doublegun"}, {"ID_GESTURE_DUNNO", 0xB0DC570164161DF6ull, "dunno"},
        {"ID_GESTURE_FINGERWAG", 0xCF3D7CDC67C109EAull, "fingerwag"}, {"ID_GESTURE_FISTS", 0xE0A914A40BF94EF2ull, "fists"},
        {"ID_GESTURE_BICEPFLEX", 0x151E783EEA2F0CBEull, "flex"}, {"ID_GESTURE_FLIPTABLE", 0x60C67224E6FDCC28ull, "fliptable"},
        {"ID_GESTURE_FONZ", 0xD1396FDCA3740CF8ull, "fonz"}, {"ID_GESTURE_FREEDOM", 0xD85E25F874803D8Bull, "freedom"},
        {"ID_GESTURE_FU", 0x9A1F454A38F70280ull, "fu"}, {"ID_GESTURE_GETAWAY", 0xC807B0CB9B8E44B4ull, "getouttheway"},
        {"ID_GESTURE_GETOUTTAHERE", 0x6C53A0716D15EFE2ull, "getoutahere"}, {"ID_GESTURE_HANDCUFFS", 0x7CD55C9E294B931Dull, "handcuffs"},
        {"ID_GESTURE_PUMP_HI", 0xB0742355DC5B5C9Bull, "pumphigh"}, {"ID_GESTURE_PUMP_LO", 0xA93DD26DE9C84EA6ull, "pumplow"},
        {"ID_GESTURE_PREWIND", 0x62CB73DE4DD6FD86ull, "prewind"}, {"ID_GESTURE_PEACE", 0x362C06C263B593BDull, "peace"},
        {"ID_GESTURE_FINGERPOINT", 0x7138813FCD93E42Dull, "fingerpoint"}, {"ID_GESTURE_RAISEROOF", 0xE6A8E1C2514E0095ull, "raisetheroof"},
        {"ID_GESTURE_SHAKA", 0x79027F8466FFA848ull, "shaka"}, {"ID_GESTURE_SHRUG", 0x04883DF1614F6CA0ull, "shrug"},
        {"ID_GESTURE_SKY", 0x55A60F8BF2E662E8ull, "sky"}, {"ID_GESTURE_SNAP", 0xEAA19B768D9B222Full, "snap"},
        {"ID_GESTURE_SOULARCH", 0xF7B057149574EF35ull, "soularch"}, {"ID_GESTURE_SPOCK", 0x1EF1DE28802EA038ull, "spock"},
        {"ID_GESTURE_SURFSUP", 0xB5E67EC99EADFAE8ull, "surfsup"}, {"ID_GESTURE_SWINGHIGH", 0xF45B889FCD9831A7ull, "swinghigh"},
        {"ID_GESTURE_SWINGLOW", 0x4751C21A35429D0Bull, "swinglow"}, {"ID_GESTURE_THROWARMS", 0x130FF44033181BB6ull, "throwarms"},
        {"ID_GESTURE_THMB_DWN", 0x81C7C64D5290E218ull, "thumbsdown"}, {"ID_GESTURE_WINGS", 0xCB97CA0E1DDBDF14ull, "wings"},
        {"ID_GESTURE_YARDSALE", 0xBD81B91A70FB59B1ull, "yardsale"}}};
    return table;
}

// ==== saves ==== cac::Record <-> CACRecord (create_skater.hpp; research/SAVE_SKATER_TEAM_GRAPHICS.md section 3)
namespace {
std::string hex16(std::uint64_t v) { char b[20]; std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(v)); return b; }
CacPartId part_id(const PartDb& db, int index) {
    if (index < 0) return {};
    const auto& p = db.parts[static_cast<std::size_t>(index)];
    return {hex64(p.model), hex64(p.material)};
}
// The part each colour slot tints (CASAssembler::CorrectColours 0x8253FFA8; CREATE_A_SKATER.md): -1 = none or not traced (the
// loaded part id stays). Slots 7, 8 and 11 never carry one in the samples.
constexpr std::array<int, 13> kColourPart{hat, hair, rostral, arm, leg, outer_torso, -1, -1, -1, outer_torso, sock, -1, pants};
// The part a stamp key is printed on (0 hat, 1 shirt, 2 board, 3 upper tattoo, 4 lower tattoo).
constexpr std::array<int, 5> kStampPart{hat, outer_torso, skate_board, arm, leg};
} // namespace

cac::Record cac::record_from_save(const CacRecordData& d, const PartDb& db, const AttribDb& attrib, const Record& defaults) {
    Record r = defaults;
    r.male = d.male;
    r.body = d.body().empty() ? "average" : d.body();
    r.installed.fill(-1);
    for (int s = 0; s < slot_count; ++s)
        if (const auto& id = d.installed[static_cast<std::size_t>(s)]; id.valid())
            if (const auto* p = db.find(hex16(id.model), hex16(id.material)); p && p->slot == s) r.installed[static_cast<std::size_t>(s)] = p->index;
    r.truck = d.truck;
    r.wheel = d.wheel;
    r.stance = static_cast<int>(d.stance);
    r.style = static_cast<int>(d.style);
    r.posture = static_cast<int>(d.posture);
    for (std::size_t k = 0; k < 4; ++k) r.gestures[k] = static_cast<int>(d.gestures[k]);
    for (std::size_t z = 0; z < std::min<std::size_t>(19, d.custom.morphs.size()); ++z) r.morphs[z] = d.custom.morphs[z];
    for (std::size_t s = 0; s < 13; ++s) {
        const auto* c = d.colour_ids[s] == ~std::uint64_t(0) ? nullptr : attrib.by_key("cac_colour", d.colour_ids[s]);
        r.colours[s] = c ? c->name : std::string();
    }
    r.stamps.clear();
    for (const auto& st : d.custom.stamps)
        if (!st.user_gen && st.key <= 4) r.set_stamp(st.key, st.path, hex16(st.stamp_material));
    for (std::size_t z = 0; z < 5; ++z) r.locations[z] = d.custom.locations[z] == 0xFFFFFFFFu ? -1 : static_cast<int>(d.custom.locations[z]);
    r.placements = d.custom.placements;
    r.topless = d.custom.topless;
    return r;
}

bool cac::record_to_save(const Record& r, CacRecordData& d, const PartDb& db, const AttribDb& attrib) {
    const Record before = record_from_save(d, db, attrib, r);
    bool look = false;
    if (r.male != before.male) { d.male = d.custom.male = r.male; look = true; }
    if (r.body != before.body) { d.set_body(r.body); look = true; }
    std::array<bool, slot_count> part_changed{};
    for (std::size_t s = 0; s < slot_count; ++s) {
        if (r.installed[s] == before.installed[s]) continue;
        part_changed[s] = look = true;
        d.installed[s] = part_id(db, r.installed[s]);
        auto& owned = d.owned[s];
        if (d.installed[s].valid() && std::find(owned.begin(), owned.end(), d.installed[s]) == owned.end()) {
            std::size_t total = 0;
            for (const auto& list : d.owned) total += list.size();
            if (total < 6000) {
                owned.push_back(d.installed[s]);
                if (d.owned_pad.size() >= 16) d.owned_pad.resize(d.owned_pad.size() - 16); // one filler entry fewer
            }
        }
    }
    if (r.truck != before.truck) d.truck = r.truck;
    if (r.wheel != before.wheel) d.wheel = r.wheel;
    if (r.stance != before.stance) d.stance = static_cast<std::uint32_t>(r.stance);
    if (r.style != before.style) d.style = static_cast<std::uint32_t>(r.style);
    if (r.posture != before.posture) d.posture = static_cast<std::uint32_t>(r.posture);
    for (std::size_t k = 0; k < 4; ++k)
        if (r.gestures[k] != before.gestures[k]) d.gestures[k] = static_cast<std::uint32_t>(r.gestures[k]);
    if (d.custom.morphs.size() < 19) d.custom.morphs.resize(19, 0.f);
    for (std::size_t z = 0; z < 19; ++z)
        if (r.morphs[z] != before.morphs[z]) { d.custom.morphs[z] = r.morphs[z]; look = true; }
    // colours: the palette id (record) and the rendered values (Customizations) of every changed slot; eyebrow and facial hair
    // follow the hair colour while they showed it (SetColourForZone keeps them equal in 612 of 732 samples)
    const auto entry = [&](std::uint32_t slot) -> CacCustomizations::Colour& {
        for (auto& e : d.custom.colours) if (e.slot == slot) return e;
        auto& e = d.custom.colours.emplace_back();
        e.slot = slot;
        return e;
    };
    const auto swatch = [&](CacCustomizations::Colour& e, const Collection& c) {
        const auto b = field_vec(attrib, c, kColourBase), h = field_vec(attrib, c, kColourHighlight);
        e.base = {b[0], b[1], b[2]};
        e.highlight = {h[0], h[1], h[2]};
    };
    for (std::uint32_t s = 0; s < 13; ++s) {
        const auto* c = r.colours[s].empty() ? nullptr : attrib.find("cac_colour", r.colours[s]);
        const bool colour_changed = r.colours[s] != before.colours[s];
        const int tinted = kColourPart[s];
        if (colour_changed) {
            look = true;
            d.colour_ids[s] = c ? hex64(c->key) : ~std::uint64_t(0);
            const auto old = entry(s); // a copy: entry() may grow the list
            if (c) swatch(entry(s), *c);
            if (s == 1 && c)
                for (const std::uint32_t follower : {7u, 8u})
                    if (r.colours[follower] == before.colours[follower]) {
                        auto& f = entry(follower);
                        if (f.base == old.base && f.highlight == old.highlight) swatch(f, *c);
                    }
        }
        if (tinted >= 0 && (colour_changed || part_changed[static_cast<std::size_t>(tinted)]))
            entry(s).part = part_id(db, r.installed[static_cast<std::size_t>(tinted)]);
    }
    // stamps: per key, a changed or removed built-in graphic; online graphics are not in the Record and stay
    for (int k = 0; k < 5; ++k) {
        const auto* now = r.stamp(k);
        const auto* was = before.stamp(k);
        if ((now == nullptr) == (was == nullptr) && (!now || *now == *was)) continue;
        look = true;
        auto& list = d.custom.stamps;
        const auto built_in = [&](const CacCustomizations::Stamp& s) { return s.key == k && !s.user_gen; };
        if (!now) { std::erase_if(list, built_in); continue; }
        auto at = std::find_if(list.begin(), list.end(), [&](const CacCustomizations::Stamp& s) { return s.key == k; });
        if (at == list.end()) {
            if (list.size() >= d.custom.stamp_max) continue;
            at = list.insert(list.end(), CacCustomizations::Stamp{});
        }
        at->path = now->path;
        at->stamp_material = hex64(now->material);
        at->user_gen = 0;
        at->key = static_cast<std::uint8_t>(k);
        at->part = part_id(db, r.installed[static_cast<std::size_t>(kStampPart[static_cast<std::size_t>(k)])]);
    }
    for (std::size_t z = 0; z < 5; ++z)
        if (r.locations[z] != before.locations[z]) { d.custom.locations[z] = r.locations[z] < 0 ? 0xFFFFFFFFu : static_cast<std::uint32_t>(r.locations[z]); look = true; }
    for (std::size_t z = 0; z < 5; ++z)
        if (r.placements[z] != before.placements[z]) { d.custom.placements[z] = r.placements[z]; look = true; }
    if (r.topless != before.topless) { d.custom.topless = r.topless; look = true; }
    return look;
}

bool CasSession::saved() const {
    std::error_code ec;
    if (from_save || skate3::io::exists(record_path, ec)) return true;
    if (!profile) return false;
    try {
        const auto cac = profile->skaters();
        return cac && cac->records[0] && cac->records[0]->unparsed.empty();
    } catch (const std::exception&) {
        return false;
    }
}

bool CasSession::switch_slot(int s) {
    if (s < 0 || s > 4 || !ensure_loaded() || !profile) return false;
    try {
        const auto cac = profile->skaters();
        const bool stored = cac && cac->records[static_cast<std::size_t>(s)] && cac->records[static_cast<std::size_t>(s)]->unparsed.empty();
        if (!stored && s != 0) return false;
        Record defaults;
        defaults.morphs = default_morphs;
        record = stored ? record_from_save(*cac->records[static_cast<std::size_t>(s)], parts, attrib, defaults) : started_with;
        undo = record;
        closet = {};
        preview = -1;
        cac_slot = s;
        load_closet(); // ==== closet ==== back at the player (slot 0): their other-gender outfit again (a teammate has none)
        dirty = false;
        ++revision;
        std::cout << "CAS_SAVE editing CAC slot " << s << " of " << profile->path().string() << '\n';
        return true;
    } catch (const std::exception& e) {
        std::cout << "CAS_SAVE slot " << s << " not read: " << e.what() << '\n';
        return false;
    }
}

// ==== closet ==== (HOST) the player's other-gender outfit beside their save (load_closet reads it back); the worn gender's file
// goes, its outfit is the record itself. The other gender's file is only ever replaced, never removed: an entry this session
// does not hold (create_skater.hpp) is still the player's outfit.
namespace {
const char* closet_name(bool male) { return male ? "closet-male.txt" : "closet-female.txt"; }
}
std::filesystem::path CasSession::closet_file(bool male) const {
    return (profile && !profile->path().empty() ? profile->path().parent_path() : record_path.parent_path()) / closet_name(male);
}
void CasSession::save_closet() const {
    std::error_code ec;
    const bool other = !record.male;
    if (const auto& o = closet[other ? 0 : 1]; o && o->male == other) {
        o->save(closet_file(other), parts);
        // (the file an older build kept beside record_path: read once by load_closet, then this one is the outfit)
        if (const auto old = record_path.parent_path() / closet_name(other); old != closet_file(other)) skate3::io::remove(old, ec);
    }
    skate3::io::remove(closet_file(record.male), ec);
    skate3::io::remove(record_path.parent_path() / closet_name(record.male), ec);
}
bool CasSession::load_closet() {
    if (cac_slot != 0) return false;
    const bool other = !record.male;
    auto& entry = closet[other ? 0 : 1];
    if (entry) return true;
    Record o;
    o.morphs = default_morphs;
    auto file = closet_file(other);
    if (!o.load(file, parts)) { // an older build's place
        file = record_path.parent_path() / closet_name(other);
        if (!o.load(file, parts)) return false;
    }
    if (o.male != other) return false;
    // a body part its file names that this run has not takes that gender's default part
    const Assembler a{parts};
    int filled = 0;
    for (const int s : {arm, feet, hair, organ, rostral})
        if (o.installed[static_cast<std::size_t>(s)] < 0)
            if (const int d = a.default_part(s, other); d >= 0) { o.installed[static_cast<std::size_t>(s)] = d; ++filled; }
    std::cout << "CAS_CLOSET the " << (other ? "male" : "female") << " outfit kept from an earlier visit (" << file.generic_string() << ")"
              << (filled ? ", " + std::to_string(filled) + " body part(s) at the default" : std::string()) << '\n';
    entry = std::move(o);
    return true;
}
void CasSession::save_record() {
    if (cac_slot == 0) record.save(record_path, parts); // (the readable mirror is the player's)
    if (cac_slot == 0) save_closet(); // ==== closet ====
    if (!profile) return;
    try {
        auto cac = profile->skaters().value_or(CacBackEndData{});
        auto& slot = cac.records[static_cast<std::size_t>(cac_slot)];
        if (!slot || !slot->unparsed.empty()) slot = CacRecordData::fresh(record.male);
        const bool prior_gender = slot->male;
        const auto old_parts = slot->installed;
        const bool look = record_to_save(record, *slot, parts, attrib);
        std::string recipe = "unchanged";
        if (look || slot->recipe.empty()) { // the game renders the recipe: rebuild it from the parts (save_cac_recipe.hpp)
            if (!recipe_db) recipe = "not rebuilt (no part database loaded): the game shows the old look until its own Edit Skater runs";
            else {
                auto hints = cac_recipe_hints(slot->recipe, *recipe_db);
                for (int s = 0; s < slot_count; ++s) // per-LOD shapes only carry over for unchanged parts
                    if (!(old_parts[static_cast<std::size_t>(s)] == slot->installed[static_cast<std::size_t>(s)])) hints.per_lod.erase(slot_name(s));
                if (!(old_parts[hat] == slot->installed[hat]) || !(old_parts[outer_torso] == slot->installed[outer_torso])) hints.per_lod.erase("Hair");
                if (auto rebuilt = build_cac_recipe(*slot, *recipe_db, hints)) { slot->recipe = std::move(*rebuilt); recipe = "rebuilt"; }
                else recipe = "kept: a part is not in the cas_db (DLC), the game shows the old look until its own Edit Skater runs";
            }
        }
        profile->set_skaters(cac);
        // FrontEndState_CaC::UpdateStatsAndAchievements 82603128 and PartCount 82DDF2E0.
        if (cac_slot == 0) { // (the player's statistics)
            auto& stats = profile->statistics();
            if (prior_gender != slot->male) stats.add(Statistic::gender_changes, 1.f);
            const auto board_count = slot->owned[skate_board].size() + (slot->installed[skate_board].valid() ? 1u : 0u);
            stats.set(Statistic::boards_owned, static_cast<float>(board_count));
        }
        profile->write();
        // CASShutdownOperation::OnCompleteImpl 82544828 requests the profile save only when the CAS record changed (+29 from
        // the record's changed byte, CASSimManager::Shutdown 825361A0): the centred icon only then.
        const bool edited = look || prior_gender != slot->male;
        if (edited) save_icon::notify_write();
        if (cac_slot == 0) from_save = true;
        std::cout << "CAS_SAVE slot " << cac_slot << " written to " << profile->path().string() << " (recipe " << recipe << ")"
                  << (edited ? "" : ", unchanged: no save icon") << '\n';
    } catch (const std::exception& e) {
        std::cout << "CAS_SAVE not written to the profile save: " << e.what() << '\n';
    }
}

bool CasSession::unlocked(std::uint32_t category, std::string_view name) const {
    if (category == unlock_clothing_sponsor && cac::port_code_gated_unlock(name)) return true; // PORT POLICY (cas_unlock_policy.hpp)
    const auto hash = native_unlock_name_hash(name);
    if (sources && sources->dlc_granted(category, hash)) return true; // a DLC's data/unlocks/*.unlock (LoadUnlocksFromFiles)
    if (career_unlocks) return career_unlocks->contains(category, hash);
    if (profile) try {
        if (const auto granted = profile->unlocks()) return granted->contains(category, hash);
    } catch (const std::exception&) {}
    return false;
}

bool CasSession::locked(const Part& p) const { // either of a part's two names opens it
    const auto &name = parts.text(p, unlock), &sponsor = parts.text(p, sponsor_unlock);
    return career_unlocks && !(name.empty() && sponsor.empty()) && !unlocked(unlock_clothing, name) && !unlocked(unlock_clothing_sponsor, sponsor);
}
bool CasSession::is_new(const Part& p) const { // 0x82503B60: the profile record's byte; what a pack gives is never new
    return career_unlocks && (career_unlocks->is_new(unlock_clothing, native_unlock_name_hash(parts.text(p, unlock))) ||
                              career_unlocks->is_new(unlock_clothing_sponsor, native_unlock_name_hash(parts.text(p, sponsor_unlock))));
}

bool CasSession::ensure_loaded() {
    if (loaded) return true;
    if (!sources && open_sources) sources = open_sources();
    bool from_db = false; // ==== DLC ==== the cas_db TU3 picks (base + DLC packs), else the exported base list
    if (sources && sources->db) {
        std::vector<int> mounted;
        for (const auto& r : sources->recipes) mounted.push_back(r.version);
        // CACPartDB::Initialize: the part table of the .recipe the game loads; its .xml twin only if that file cannot be read
        const auto& name = sources->recipes[static_cast<std::size_t>(sources->chosen)].name;
        const char* from = ".recipe";
        try {
            if (!sources->part_recipe) throw std::runtime_error("not found");
            from_db = parts.load_recipe(*sources->part_recipe, mounted, sources->version());
        } catch (const std::exception& e) {
            std::cout << "CAS_PARTS " << name << ".recipe unreadable (" << e.what() << "): the part rows of its .xml twin instead\n";
            from_db = parts.load(*sources->db, mounted, sources->version());
            from = ".xml";
        }
        if (!recipe_db) recipe_db = sources->db;
        std::size_t dlc = 0, listed = 0;
        for (const auto& p : parts.parts) if (!parts.text(p, dlc_id).empty()) { ++dlc; listed += parts.dlc_owned(p) ? 1 : 0; }
        std::cout << "CAS_PARTS part database " << name << from << ": " << parts.parts.size()
                  << " parts, " << dlc << " DLC parts (" << listed << " of installed packs)\n";
    }
    // the game's own data only: the part database from createacharacter.big (+ DLC), the Attrib collections from db.big (no
    // converted parts.txt / attrib.txt)
    if (!from_db) {
        std::cout << "CAS_PARTS no part database: Edit Skater needs the game's data/content/createacharacter.big\n";
        return false;
    }
    if (db_big.empty()) db_big = find_cas_game_file("big/db.big");
    try {
        if (db_big.empty() || !attrib.load_db_big(db_big)) {
            std::cout << "CAS_ATTRIB no cac_* collections: Edit Skater needs the game's data/big/db.big\n";
            return false;
        }
    } catch (const std::exception& e) {
        std::cout << "CAS_ATTRIB " << db_big.string() << " unreadable: " << e.what() << '\n';
        return false;
    }
    std::cout << "CAS_ATTRIB " << attrib.all().size() << " cac_* / sponsor collections from " << db_big.string() << '\n';
    // FrontEndState_CaC ctor: AttribSysUtils::GetCollections(sponsor) 0x828DA0D8 keeps the leaf collections (none names them as
    // parent), ordered by collection key: the Brands filter list
    const auto sponsors = attrib.of_class("sponsor");
    brands.clear();
    for (const auto* s : sponsors)
        if (std::none_of(sponsors.begin(), sponsors.end(), [&](const Collection* c) { return c->parent == s->name; })) brands.push_back(s);
    std::sort(brands.begin(), brands.end(), [](const Collection* a, const Collection* b) { return std::stoull(a->key, nullptr, 16) < std::stoull(b->key, nullptr, 16); });
    Record defaults;
    for (const auto* m : attrib.of_class("cac_morph_params")) { // CASMorphParams::GetDefaultSetting: the authored default
        const auto zone = attrib.field(*m, kMorphZone);
        if (!m->parent.empty() && !zone.empty()) {
            const auto z = static_cast<std::size_t>(std::atoi(zone.c_str()));
            if (z < defaults.morphs.size()) defaults.morphs[z] = field_float(attrib, *m, kMorphDefault);
        }
    }
    default_morphs = defaults.morphs; // ==== gender switch ==== InitializePlayer's
    bool have = false; // ==== saves ==== the profile's skater first (CAC slot 0 of SKATER.P)
    std::vector<std::tuple<int, std::string, std::string>> saved_parts; // slot, model, material as the record names them
    if (profile) try {
        if (const auto cac = profile->skaters(); cac && cac->records[0] && cac->records[0]->unparsed.empty()) {
            record = record_from_save(*cac->records[0], parts, attrib, defaults);
            have = from_save = true;
            for (int s = 0; s < slot_count; ++s)
                if (const auto& id = cac->records[0]->installed[static_cast<std::size_t>(s)]; id.valid())
                    saved_parts.emplace_back(s, hex16_id(id.model), hex16_id(id.material));
            std::cout << "CAS_SAVE skater read from " << profile->path().string() << " (CAC slot 0)\n";
        }
    } catch (const std::exception& e) {
        std::cout << "CAS_SAVE the profile's skater is not used: " << e.what() << '\n';
    }
    if (!have && record.load(record_path, parts)) {
        skate3::io::ifstream txt(record_path);
        for (std::string line; std::getline(txt, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const auto c = split(line, '\t');
            if (c.size() < 4 || c[0] != "part") continue;
            const auto s = std::find(kSlotNames.begin(), kSlotNames.end(), c[1]) - kSlotNames.begin();
            if (s < slot_count) saved_parts.emplace_back(static_cast<int>(s), c[2], c[3]);
        }
        have = true;
    }
    // PORT POLICY (not TU3): a part the .xml lists but TU3's part table has not (the two pedestrian_low variants,
    // research/CAS_PART_TABLE.md) can only come from a record an older port build saved while it listed them. The slot takes its
    // default part (GetDefaultPartID, as a new player's), so the skater keeps a torso; Finish writes it into the save.
    for (const auto& [s, model, material] : saved_parts) {
        if (record.installed[static_cast<std::size_t>(s)] >= 0 || parts.find(model, material) || !sources || !sources->db) continue;
        const auto m = sources->db->models.find(std::strtoull(model.c_str(), nullptr, 16));
        if (m == sources->db->models.end()) continue;
        const auto want = std::strtoull(material.c_str(), nullptr, 16);
        bool listed = false;
        for (const auto& l : m->second.lods)
            if (l.index == 0)
                for (const auto& inst : l.instances)
                    for (const auto& v : inst) listed = listed || v.first == want;
        if (!listed) continue;
        record.installed[static_cast<std::size_t>(s)] = Assembler{parts}.default_part(s, record.male);
        std::cout << "CAS_RECORD " << slot_name(s) << " " << m->second.name << " / " << material
                  << " is not in TU3's part table (an older build listed it): the slot's default part instead\n";
    }
    // The default skater: TU3's new-player recipe, miscload.big data/cacrecipes/SavedRecipeFallbackMale.bin, read as any saved
    // skater is (record_from_save). ==== retail direct ==== (2026-11-23) it replaces private/cas/profile.txt (cas_setup.py's edited
    // copy of the same preset: its hair, feet / deck / wheel variants and the slot-22 part differed); that file is only read when
    // the game data has no recipe.
    Record fallback = defaults;
    bool fallback_from_game = false;
    if (const auto misc = find_cas_game_file("big/miscload.big"); !misc.empty()) try {
        const BigArchive big(misc);
        if (const auto* e = big.find("data/cacrecipes/SavedRecipeFallbackMale.bin")) {
            const auto data = decode_cac_record(big.read(*e));
            if (cac_record_valid(data)) {
                fallback = record_from_save(data, parts, attrib, defaults);
                int worn = 0, resolved = 0;
                for (std::size_t s = 0; s < data.installed.size(); ++s) {
                    worn += data.installed[s].valid() ? 1 : 0;
                    resolved += data.installed[s].valid() && fallback.installed[s] >= 0 ? 1 : 0;
                }
                fallback_from_game = true;
                std::cout << "CAS_DEFAULT the default skater from miscload.big SavedRecipeFallbackMale.bin: " << resolved << " / " << worn
                          << " parts found\n";
            }
        }
    } catch (const std::exception& e) { std::cout << "CAS_DEFAULT SavedRecipeFallbackMale.bin not read: " << e.what() << '\n'; }
    if (!fallback_from_game) {
        skate3::io::ifstream profile_txt(record_path.parent_path() / "profile.txt");
        for (std::string line; std::getline(profile_txt, line);) {
            std::istringstream in(line);
            std::string tag, slot, model, material;
            if (in >> tag >> slot >> model >> material && tag == "select")
                if (const auto* p = parts.find(model, material)) fallback.installed[static_cast<std::size_t>(p->slot)] = p->index;
        }
        if (fallback.installed[rostral] >= 0) fallback.male = parts.gender(parts.parts[static_cast<std::size_t>(fallback.installed[rostral])]) != PartDb::female;
    }
    if (!have) record = fallback; // first run: the default skater (the saved record, when there is one, was read above)
    // ==== saves ==== A record missing a body part (a fresh profile's empty CAC slot 0, edited from nothing: only the worn clothes
    // listed) would build without a head, arms, skin or feet; a TU3 record always holds them (it starts from the fallback recipe).
    // Fill each empty body slot from the default skater (INFERRED: CACRecord::Init's own defaults are not recovered).
    {
        int filled = 0;
        for (const int s : {arm, feet, hair, organ, rostral})
            if (record.installed[static_cast<std::size_t>(s)] < 0 && fallback.installed[static_cast<std::size_t>(s)] >= 0) {
                record.installed[static_cast<std::size_t>(s)] = fallback.installed[static_cast<std::size_t>(s)];
                ++filled;
            }
        if (filled) std::cout << "CAS_SAVE " << filled << " empty body slot(s) filled from the default skater\n";
    }
    // A record without colours (the profile's default skater): the colours its parts were authored in (INFERRED - CACRecord::Init's
    // own defaults are not recovered): skin from the head's SkinTone, hair from its hairline colour, eyes from the eye part; the
    // body name from the arms (SetSkinNormal's string, "average" by default).
    const auto pick = [&](int colour_slot, int part_index, Field f) {
        auto& c = record.colours[static_cast<std::size_t>(colour_slot)];
        if (!c.empty() || part_index < 0) return;
        const auto& want = parts.text(parts.parts[static_cast<std::size_t>(part_index)], f);
        for (const auto& col : colours_for_zone(colour_slot)) if (!want.empty() && col.value == want) { c = col.name; return; }
    };
    pick(2, record.installed[rostral], skin_tone);
    pick(1, record.installed[rostral], hairline_shadow_colour);
    pick(6, record.installed[organ], eye_colour);
    if (record.installed[arm] >= 0) {
        const auto& body = parts.text(parts.parts[static_cast<std::size_t>(record.installed[arm])], skin_normal);
        if (!body.empty() && record.body == "average") record.body = body;
    }
    // ==== closet ==== (HOST) the other gender's outfit an earlier run kept (save_closet): the first switch wears it, as TU3's closet in
    // the save does
    load_closet();
    undo = started_with = record;
    morph_undo = record.morphs;
    loaded = true;
    return true;
}
std::string CasSession::colour_value(int colour_slot) const {
    if (colour_slot < 0 || static_cast<std::size_t>(colour_slot) >= record.colours.size()) return {};
    const auto& name = record.colours[static_cast<std::size_t>(colour_slot)];
    if (name.empty()) return {};
    const auto* c = attrib.find("cac_colour", name);
    return c ? attrib.field(*c, kColourValue) : std::string();
}
namespace {
// CasSession::colour_value for any record (the session's own record, or another CAC slot's: slot_profile_text)
std::string record_colour_value(const AttribDb& attrib, const Record& r, int colour_slot) {
    if (colour_slot < 0 || static_cast<std::size_t>(colour_slot) >= r.colours.size()) return {};
    const auto& name = r.colours[static_cast<std::size_t>(colour_slot)];
    if (name.empty()) return {};
    const auto* c = attrib.find("cac_colour", name);
    return c ? attrib.field(*c, kColourValue) : std::string();
}
// built()'s correction of a record: CASAssembler::Correct 0x8253F648 (HAIR / SKIN colours), then Correct's stamp tail
// (sub_8253F9D0): a hat / shirt / board graphic needs its slot's part, and that part IsLogoable
Record corrected_record(const PartDb& parts, const AttribDb& attrib, Record r, bool going_into_game) {
    Player pl = r.installed;
    Assembler{parts}.correct(pl, r, parts.index(record_colour_value(attrib, r, 1)), parts.index(record_colour_value(attrib, r, 2)), going_into_game);
    r.installed = pl;
    for (const int key : {0, 1, 2}) {
        const int i = r.installed[static_cast<std::size_t>(key == 0 ? hat : key == 1 ? outer_torso : skate_board)];
        if (i < 0 || !parts.parts[static_cast<std::size_t>(i)].flag(is_logoable)) r.remove_stamp(key);
    }
    return r;
}
} // namespace

cac::Record CasSession::built(bool going_into_game) const {
    auto r = record;
    if (preview >= 0) r.installed[static_cast<std::size_t>(parts.parts[static_cast<std::size_t>(preview)].slot)] = preview;
    return corrected_record(parts, attrib, std::move(r), going_into_game);
}
namespace {
std::string record_profile_text(const PartDb& parts, const AttribDb& attrib, const Record& r);
} // namespace
std::string CasSession::profile_text(bool going_into_game) const { return record_profile_text(parts, attrib, built(going_into_game)); }
std::optional<std::string> CasSession::slot_profile_text(int slot) const {
    if (!loaded || !profile || slot < 0 || slot > 4) return std::nullopt;
    std::optional<CacBackEndData> cac;
    try { cac = profile->skaters(); } catch (const std::exception&) { return std::nullopt; }
    const auto& data = cac ? cac->records[static_cast<std::size_t>(slot)] : std::optional<CacRecordData>{};
    return data ? record_text(*data) : std::nullopt;
}
std::optional<std::string> CasSession::record_text(const CacRecordData& data) const {
    if (!loaded || !data.unparsed.empty() || !cac_record_valid(data)) return std::nullopt;
    Record defaults; // the authored morph defaults, as ensure_loaded (zones the save does not carry keep them)
    for (const auto* m : attrib.of_class("cac_morph_params")) {
        const auto zone = attrib.field(*m, kMorphZone);
        if (!m->parent.empty() && !zone.empty()) {
            const auto z = static_cast<std::size_t>(std::atoi(zone.c_str()));
            if (z < defaults.morphs.size()) defaults.morphs[z] = field_float(attrib, *m, kMorphDefault);
        }
    }
    return record_profile_text(parts, attrib, corrected_record(parts, attrib, record_from_save(data, parts, attrib, defaults), true));
}
namespace {
std::string record_profile_text(const PartDb& parts, const AttribDb& attrib, const Record& r) {
    std::ostringstream out;
    for (int s = 0; s < slot_count; ++s)
        if (const int i = r.installed[static_cast<std::size_t>(s)]; i >= 0)
            out << "select\t" << slot_name(s) << '\t' << parts.parts[static_cast<std::size_t>(i)].model << '\t' << parts.parts[static_cast<std::size_t>(i)].material << '\n';
    for (const auto* m : attrib.of_class("cac_morph_params")) { // a mesh target takes the weight of its blend channel
        // (cac_morph_params +4, Hash_0D38: CASMorphParams::Init 0x8253CA60 / GetTargetOrder 0x8253CF50, Morph_VMX 0x82794218
        // weight[channel]); the sliders write their zone (+8). Equal for every morph but nose length / height (crossed).
        const auto channel = attrib.field(*m, kMorphChannel), target = attrib.field(*m, kMorphTarget);
        if (m->parent.empty() || channel.empty() || target.empty()) continue;
        const auto z = static_cast<std::size_t>(std::atoi(channel.c_str()));
        if (z < r.morphs.size()) out << "scalar\tmorphs." << target << '\t' << r.morphs[z] << '\n';
    }
    out << "scalar\ttruck\t" << r.truck << "\nscalar\twheel\t" << r.wheel << "\nposture\t" << r.posture << '\n';
    for (std::size_t z = 0; z < r.colours.size(); ++z) if (!r.colours[z].empty()) out << "colour\t" << z << '\t' << r.colours[z] << '\n';
    for (int c = 0; c < static_cast<int>(r.colours.size()); ++c) { // the colourization each part takes: cac_colour base, highlight
        const int target = colour_target(parts, r.installed, c);
        const auto* col = target < 0 ? nullptr : zone_colour(attrib, r, c >= 3 && c <= 5 ? 2 : c); // GetColourZoneForComponent 0x82541310
        if (!col) continue;
        const auto b = field_vec(attrib, *col, kColourBase), h = field_vec(attrib, *col, kColourHighlight);
        out << "tint\t" << slot_name(target) << '\t' << b[0] << ',' << b[1] << ',' << b[2] << '\t' << h[0] << ',' << h[1] << ',' << h[2] << '\n';
    }
    // the stamps: the part each one decorates (key -> slot; the upper tattoo on the torso while topless), the stamp's Misc
    // material id, its zone's placement and the zone slot; cas_build.py gives the part the stamp sheet as i_decal and the
    // placement's i_customGraphic map (the set redraws the zone live from the record, map.frag)
    for (const auto& s : r.stamps) {
        if (s.key < 0 || s.key > 4) continue;
        static constexpr int kKeySlot[5] = {hat, outer_torso, skate_board, arm, leg};
        const int slot = s.key == 3 && r.topless ? outer_torso : kKeySlot[s.key];
        const auto& p = r.placements[static_cast<std::size_t>(kKeyZone[s.key])];
        out << "stamp\t" << slot_name(slot) << '\t' << s.material << '\t' << p[0] << '\t' << p[1] << '\t' << p[2] << '\t' << p[3] << '\t' << kKeyZone[s.key] << '\n';
    }
    out << "male\t" << (r.male ? 1 : 0) << "\ncorrected\n"; // tools/cas/cas_build.py builds these parts as they are
    return out.str();
}
} // namespace
std::vector<cac::Colour> CasSession::colours_for_zone(int colour_slot) const {
    // CASColourHelper::GetColoursAvailableForZone: the cac_colour family under the zone's default colour, by sort order.
    std::vector<Colour> out;
    std::string family;
    for (const auto* z : attrib.of_class("cac_colour_zone"))
        if (std::atoi(attrib.field(*z, kZoneSlot).c_str()) == colour_slot) {
            const auto d = attrib.field(*z, kZoneDefault);
            const auto colon = d.rfind(':');
            family = colon == std::string::npos ? std::string() : d.substr(colon + 1);
        }
    if (family.empty()) return out;
    for (const auto* c : attrib.of_class("cac_colour")) {
        if (c->parent != family) continue;
        Colour col;
        col.name = c->name;
        col.value = attrib.field(*c, kColourValue);
        col.swatch = field_vec(attrib, *c, kColourSwatch);
        const auto b = field_vec(attrib, *c, kColourBase), h = field_vec(attrib, *c, kColourHighlight);
        col.base = {b[0], b[1], b[2]};
        col.highlight = {h[0], h[1], h[2]};
        col.order = std::atoi(attrib.field(*c, kColourOrder).c_str());
        out.push_back(std::move(col));
    }
    std::stable_sort(out.begin(), out.end(), [](const Colour& a, const Colour& b) { return a.order < b.order; });
    return out;
}
std::string CasSession::default_colour(int colour_slot) const {
    const int zone = colour_slot >= 3 && colour_slot <= 5 ? 2 : colour_slot;
    for (const auto* z : attrib.of_class("cac_colour_zone"))
        if (std::atoi(attrib.field(*z, kZoneSlot).c_str()) == zone) {
            const auto d = attrib.field(*z, kZoneColour);
            const auto colon = d.rfind(':');
            return colon == std::string::npos ? d : d.substr(colon + 1);
        }
    return {};
}
void CasSession::set_colour(int colour_slot, const std::string& name) {
    record.colours[static_cast<std::size_t>(colour_slot)] = name;
    const auto* c = attrib.find("cac_colour", name);
    const auto value = c ? attrib.field(*c, kColourValue) : std::string(); // CASColourHelper::GetCASColourName
    auto& installed = record.installed;
    if (colour_slot == 6 && installed[organ] >= 0) { // CACPartDB::GetAlternateEyeColourPartID 0x82DDC078: this gender's eyes in the colour
        const auto& cur = parts.parts[static_cast<std::size_t>(installed[organ])];
        if (parts.text(cur, eye_colour) != value)
            for (const int i : parts.by_slot[organ]) {
                const auto& p = parts.parts[static_cast<std::size_t>(i)];
                if (p.fields[gender] == cur.fields[gender] && parts.text(p, eye_colour) == value) { installed[organ] = i; break; }
            }
    }
    if (colour_slot == 11) { // CACPartDB::GetAlternateBoardColourPartID 0x82DDC160: the first logoable CAS-only deck in the colour
        int deck = -1;           // (kInvalidPartID when none, as SetInstalledPartID then stores)
        for (const int i : parts.by_slot[skate_board]) {
            const auto& p = parts.parts[static_cast<std::size_t>(i)];
            if (!p.flag(is_used_in_game) && p.flag(is_logoable) && parts.text(p, deck_colour) == value) { deck = i; break; }
        }
        installed[skate_board] = deck;
    }
}

// ======================================================================== popups
ConfirmPopup::ConfirmPopup(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "CasPopup", {"Popup"}) {}
void ConfirmPopup::on_open() {
    armed_ = shown_ = false;
    queue_state(0);
}
// The movie hides its clip and plays its dim ramp (intro, frames 1..23) before ScreenManager.IntroComplete. Retail shows the popup
// (dim and box) whole on the frame the ramp would start (user's side-by-side capture: one frame 141 -> 7), so the intro runs to
// IntroComplete within that first update (I: the Apt catch-up that does this in retail was not traced).
void ConfirmPopup::update(double seconds) {
    if (!shown_) {
        if (auto* p = player()) {
            for (int n = 0; n < 64 && !ready(); ++n) p->advance();
            flush_states();
            p->root().set_visible(true);
        }
        shown_ = true;
    }
    RetailScreen::update(seconds);
}
bool ConfirmPopup::on_input(FeInput in) {
    if (in == FeInput::back) {
        if (!cancelable) return false;
        auto c = chosen; if (c) c(-1); return true;
    }
    if (in == FeInput::select) armed_ = true; // the picker also reports OnMenuSelect while it is built: only A picks
    update_input(key_of(in));
    return false;
}
std::optional<AptValue> ConfirmPopup::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object == "Game" && method == "OnMenuSelect") {
        if (!armed_) return AptValue{};
        const int i = args.size() > 1 ? static_cast<int>(args[1].to_number()) : 0;
        auto c = chosen;
        close();
        if (c) c(i);
        return AptValue{};
    }
    if (object != "Popup") return std::nullopt;
    if (method == "GetDescription") return AptValue::of(description);
    if (method == "GetNumOptions") return AptValue::of(static_cast<int>(options.size()));
    if (method == "GetOption") {
        const int i = args.empty() ? 0 : static_cast<int>(args[0].to_number());
        return AptValue::of(i >= 0 && static_cast<std::size_t>(i) < options.size() ? options[static_cast<std::size_t>(i)] : std::string("#"));
    }
    if (method == "IsPopupCancelable") return AptValue::of(cancelable);
    return std::nullopt;
}

// ======================================================================== the FE state
CreateSkaterScreen::CreateSkaterScreen(std::shared_ptr<const AptMovieContext> movie, CasSession& session)
    : RetailScreen(std::move(movie), "CreateSkater", {}), s_(session) {}
void CreateSkaterScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    RetailScreen::render(v, b);
    if (popup_screen && popup_screen->is_open()) popup_screen->render(v, b);
}

void CreateSkaterScreen::on_prepare() {
    if (!s_.ensure_loaded()) events.push_back("CreateSkater: no part database / Attrib collections (the game data: content/createacharacter.big, big/db.big)");
}
void CreateSkaterScreen::on_open() { // OnEnter 0x825FB0F8, then SetScreenState(EditSkaterMain)
    s_.active = true;
    if (!resume || stack_.empty()) {
        for (std::size_t m = 0; m < menus_.size(); ++m) menus_[m] = {0, 0, kMenus[m].options};
        extra_filter_ = f_all;
        preset_ = 0; // the preset instance starts on custom
        stack_.assign(1, m_main);
        s_.undo = s_.record;
        s_.morph_undo = s_.record.morphs;
    }
    resume = false;
    set_screen_state(top());
}

int CreateSkaterScreen::option_at(int menu, int index) const {
    const auto& o = menus_[static_cast<std::size_t>(menu)].options;
    return index >= 0 && static_cast<std::size_t>(index) < o.size() ? o[static_cast<std::size_t>(index)] : -1;
}
void CreateSkaterScreen::push(int menu) {
    stack_.push_back(menu);
    menus_[static_cast<std::size_t>(menu)].current = menus_[static_cast<std::size_t>(menu)].window = 0;
    set_screen_state(menu);
}
void CreateSkaterScreen::pop_to(int menu) {
    while (!stack_.empty() && top() != menu) stack_.pop_back();
    if (stack_.empty()) stack_.push_back(menu);
    set_screen_state(menu);
}
void CreateSkaterScreen::pop() {
    const int from = top();
    if (stack_.size() > 1) stack_.pop_back();
    if (from == m_part_thumbs) { s_.preview = -1; s_.camera_key = kStanding; changed(true, false); } // ClearPreview, the default camera
    if (from == m_style) s_.record.gestures = gesture_slots_;
    if (from != m_shirt_adjust && from != m_board_adjust && from != m_hat_adjust && from != m_tattoo_upper_adjust && from != m_tattoo_lower_adjust &&
        from != m_brand_graphics && from != m_team_graphics && from != m_tattoo_thumbs)
        s_.body_key = kStanding;
    set_screen_state(top());
}
void CreateSkaterScreen::changed(bool appearance, bool swap) { // revision: the built skater differs
    if (appearance) { ++s_.revision; if (swap) s_.swap_revision = s_.revision; }
    s_.dirty = true;
}

bool CreateSkaterScreen::filter_slot(int f, int slot) const {
    switch (f) {
    case f_hats: return slot == hat;
    case f_feet: return slot == feet;
    case f_accessories: return slot == accessory;
    case f_decks: return slot == skate_board;
    case f_trucks: return slot == skate_truck;
    case f_wheels: return slot == skate_wheel;
    case f_pants: return slot == pants;
    case f_glasses: return slot == glasses;
    case f_wrist: return slot == wrist_item;
    case f_piercings: case f_ear_left: case f_ear_right: case f_brow_left: case f_brow_right: case f_nose_left: case f_nose_middle: case f_nose_right: case f_lip:
        return slot == piercings;
    case f_jewellery: return slot == jewellery;
    case f_tshirts: case f_button_shirts: case f_hoodies: case f_jackets: case f_sweaters: return slot == outer_torso;
    case f_socks: return slot == sock;
    case f_hair_style: return slot == hair;
    case f_facial_hair_style: case f_eyebrow_style: return slot == rostral;
    case f_skin_normal: return current_part_ >= 0 && slot == s_.parts.parts[static_cast<std::size_t>(current_part_)].slot;
    default: return false;
    }
}
bool CreateSkaterScreen::accept(int f, const Part& p) const {
    const auto& db = s_.parts;
    const auto field = [&](Field k) -> const std::string& { return db.text(p, k); };
    const Part* cur = current_part_ >= 0 ? &db.parts[static_cast<std::size_t>(current_part_)] : nullptr;
    switch (f) {
    case f_tshirts: return field(top_type) == "tshirt" || field(top_type) == "ls_tshirt";
    case f_button_shirts: return field(top_type) == "buttonshirt";
    case f_hoodies: return field(top_type) == "hoody";
    case f_jackets: return field(top_type) == "jacket";
    case f_sweaters: return field(top_type) == "sweater";
    case f_socks: return field(sock_style) != "tiny";
    case f_ear_left: return field(location) == "ear_left";
    case f_ear_right: return field(location) == "ear_right";
    case f_brow_left: return field(location) == "brow_left";
    case f_brow_right: return field(location) == "brow_right";
    case f_nose_left: return field(location) == "nose_left";
    case f_nose_middle: return field(location) == "nose_middle";
    case f_nose_right: return field(location) == "nose_right";
    case f_lip: return false; // Lip Piercings: no part carries a lip location (I)
    case f_hair_style: return field(hair_model_type) == "full";
    case f_eyebrow_style: case f_facial_hair_style: { // 0x825F3DA8 / 0x825F3F38: heads like the current one but this style
        if (!cur) return false;
        const auto same = [&](Field k) { return p.fields[k] == cur->fields[k]; };
        if (!same(gender) || !same(skin_tone) || !same(hairline_shadow_colour) || !same(hairline_shadow_style)) return false;
        if (f == f_facial_hair_style) return same(eyebrow_style);
        if (!same(facial_hair_style)) return false;
        return !(s_.record.male && field(eyebrow_style) == "style7");
    }
    case f_skin_normal: return cur && p.fields[skin_tone] == cur->fields[skin_tone];
    case f_new: return s_.is_new(p);
    case f_owned: return !s_.locked(p); // OwnedFilter: costs are not charged (every unlocked part is owned, HOST)
    case f_locked: return s_.locked(p);
    case f_dlc: return field(dlc_id) != "";
    case f_brands: return p.fields[manufacturer_id] == s_.fe.brand; // the brand filter: ManufacturerID == the sponsor's name
    default: return !p.flag(is_used_in_game); // the slot filters 0x825F3230
    }
}
void CreateSkaterScreen::update_parts_list() { // UpdatePartsList 0x82603480 -> CASSimManager::GetParts 0x825368A8
    parts_.clear();
    const auto& db = s_.parts;
    const auto hidden = hidden_unlocks(s_);
    const auto is_hidden = [&](std::uint16_t id) { return id != missing16 && std::find(hidden.begin(), hidden.end(), id) != hidden.end(); };
    for (int slot = 0; slot < slot_count; ++slot) {
        if (!filter_slot(part_filter_, slot)) continue;
        for (const int i : db.by_slot[static_cast<std::size_t>(slot)]) {
            const auto& p = db.parts[static_cast<std::size_t>(i)];
            if (!db.dlc_owned(p)) continue; // GetParts: a DLC part of a pack that is not installed
            if (p.flag(is_used_in_game) || !accept(part_filter_, p)) continue;
            const auto g = db.gender(p);
            if (s_.record.male ? g == PartDb::female : g == PartDb::male) continue;
            if (is_hidden(p.fields[unlock]) || is_hidden(p.fields[sponsor_unlock])) continue;
            if (extra_filter_ != f_all && !accept(extra_filter_, p)) continue;
            parts_.push_back(i);
        }
    }
    // PruneWearStyles 0x82539188: decks, pants, hats and shirts keep one entry per wear-style group - its IsDefaultWearStyle member
    // where it has one, else its first member, moved to the end (first-seen order)
    std::vector<int> pruned;
    if (!parts_.empty()) {
        const int slot = db.parts[static_cast<std::size_t>(parts_.front())].slot;
        if (slot != skate_board && slot != pants && slot != hat && slot != outer_torso) pruned = parts_;
        else {
            std::vector<std::uint16_t> seen;
            std::vector<int> kept;
            for (const int i : parts_) {
                const auto& p = db.parts[static_cast<std::size_t>(i)];
                const auto k = db.wear_style_group(p);
                if (k == missing16) { pruned.push_back(i); continue; }
                if (std::find(seen.begin(), seen.end(), k) == seen.end()) {
                    seen.push_back(k);
                    if (!p.flag(is_default_wear_style)) { kept.push_back(i); continue; }
                    pruned.push_back(i);
                    continue;
                }
                if (!p.flag(is_default_wear_style)) continue;
                const auto q = std::find_if(kept.begin(), kept.end(), [&](int x) { return db.wear_style_group(db.parts[static_cast<std::size_t>(x)]) == k; });
                if (q != kept.end()) { kept.erase(q); pruned.push_back(i); }
            }
            pruned.insert(pruned.end(), kept.begin(), kept.end());
        }
    }
    parts_ = std::move(pruned);
    sort_parts(parts_);
}
void CreateSkaterScreen::sort_parts(std::vector<int>& list) const { // SortPartList 0x826035F0
    // by brand (ManufacturerID, "no_brand" when untagged; strcmp order - ties keep the database order, INFERRED: TU3's
    // eastl::quick_sort is not stable); then colourizable / logoable parts go to the front (each inserted at the front, so in
    // reverse), the "skate" brand and the unbranded to the end.
    const auto& db = s_.parts;
    const auto brand = [&](int i) { const auto& b = db.text(db.parts[static_cast<std::size_t>(i)], manufacturer_id); return b.empty() ? std::string("no_brand") : b; };
    std::stable_sort(list.begin(), list.end(), [&](int a, int b) { return std::strcmp(brand(a).c_str(), brand(b).c_str()) < 0; });
    std::vector<int> styled, skate, unbranded, rest;
    for (const int i : list) {
        const auto& p = db.parts[static_cast<std::size_t>(i)];
        if (p.flag(is_colourizable) || p.flag(is_logoable)) styled.push_back(i);
        else if (brand(i) == "skate") skate.push_back(i);
        else if (brand(i) == "no_brand") unbranded.push_back(i);
        else rest.push_back(i);
    }
    list.assign(styled.rbegin(), styled.rend());
    list.insert(list.end(), rest.begin(), rest.end());
    list.insert(list.end(), skate.begin(), skate.end());
    list.insert(list.end(), unbranded.begin(), unbranded.end());
}
std::vector<int> CreateSkaterScreen::wear_alternates(int part) const { // CASSimManager::GetWearStyleAlternates 0x82538D38
    std::vector<int> out;
    if (part < 0) return out;
    const auto& db = s_.parts;
    const auto& p = db.parts[static_cast<std::size_t>(part)];
    out.push_back(part); // the part itself first
    const bool is_hat = p.slot == hat;
    if (p.fields[style_subcategory] == missing16 && !is_hat) return out;
    const auto key = is_hat && p.fields[style_subcategory] == missing16 ? p.fields[material_variant_name] : p.fields[style_subcategory];
    for (const int i : db.by_slot[static_cast<std::size_t>(p.slot)]) { // WearStyleFilter (vtable 0x822FE954) through GetParts
        const auto& c = db.parts[static_cast<std::size_t>(i)];
        if (i == part || !db.dlc_owned(c) || c.flag(is_used_in_game) || c.fields[gender] != p.fields[gender]) continue;
        const bool match = is_hat ? (c.fields[style_subcategory] != missing16 ? c.fields[style_subcategory] == key : c.fields[material_variant_name] == key)
                                  : c.fields[style_subcategory] == key;
        if (match) out.push_back(i);
    }
    return out;
}
std::string CreateSkaterScreen::part_status(int part) const { // GetPartStatus 0x825FF5E8
    if (part < 0) return "none";
    const auto& db = s_.parts;
    const auto& p = db.parts[static_cast<std::size_t>(part)];
    const int worn = s_.record.installed[static_cast<std::size_t>(p.slot)];
    if (worn == part) return "owned";
    if (worn >= 0) for (const int alt : wear_alternates(worn)) if (alt == part) return "owned";
    if (accept(f_locked, p)) return "locked";
    if (accept(f_dlc, p)) return "dlc";
    return "none";
}

std::vector<const Collection*> CreateSkaterScreen::presets() const { // GetCollections(cac_presets): the leaf presets by key
    const auto all = s_.attrib.of_class("cac_presets");
    std::vector<const Collection*> out;
    for (const auto* p : all)
        if (std::none_of(all.begin(), all.end(), [&](const Collection* c) { return c->parent == p->name; })) out.push_back(p);
    std::sort(out.begin(), out.end(), [](const Collection* a, const Collection* b) { return std::stoull(a->key, nullptr, 16) < std::stoull(b->key, nullptr, 16); });
    return out;
}
bool CreateSkaterScreen::preset_male(const Collection& c) const { return s_.attrib.field(c, "male") == "1"; } // sub_825E7BF0
int CreateSkaterScreen::preset_number(const Collection& c) const { return std::atoi(s_.attrib.field(c, "Hash_0DF636FBCE4D41B0").c_str()); } // sub_825E7C48
std::vector<int> CreateSkaterScreen::stamp_parts(bool brand, bool team, bool tattoo, const Collection* category) const {
    // sub_8253E4D8 over the Misc parts (GetParts slot 10) by MaterialVariantName: RemovePlaceholderStamps 0x8253EC90 drops
    // "logoEmpty"; "logo_" only for brand lists, "team_logo_" only for team lists; tattoo lists keep the category's tattoos
    // (TattooCategory = its number, or no category when the category's flag Hash_4E26F3294AAED961 is set: category1), other
    // lists drop "tattoo_"; "team_brand_logo_" never.
    std::vector<int> out;
    const auto& db = s_.parts;
    const auto starts = [](const std::string& s, std::string_view p) { return s.compare(0, p.size(), p) == 0; };
    for (const int i : db.by_slot[misc]) {
        const auto& p = db.parts[static_cast<std::size_t>(i)];
        const auto& name = db.text(p, material_variant_name);
        if (name.find("logoEmpty") != std::string::npos) continue;
        if (!brand && starts(name, "logo_")) continue;
        if (!team && starts(name, "team_logo_")) continue;
        if (tattoo) {
            if (category) {
                const auto& own = db.text(p, tattoo_category);
                if (own.empty() ? std::atoi(s_.attrib.field(*category, "Hash_4E26F3294AAED961").c_str()) == 0
                                : _stricmp(own.c_str(), s_.attrib.field(*category, "Hash_C283F7484D8204B6").c_str()) != 0)
                    continue;
            }
        } else if (starts(name, "tattoo_")) continue;
        if (starts(name, "team_brand_logo_")) continue;
        out.push_back(i);
    }
    return out;
}
void CreateSkaterScreen::set_screen_state(int menu) { // SetScreenState 0x82600AF8
    const auto& db = s_.parts;
    const int old_banner = banner_;
    auto& options = menus_[static_cast<std::size_t>(menu)].options;
    const auto installed = [&](int slot) { return s_.record.installed[static_cast<std::size_t>(slot)]; };
    switch (menu) {
    case m_body_mods:
        banner_ = 1;
        options = {56, 57, 59, 58, 75, 61};
        if (s_.record.male) options.push_back(60); // facial hair: males only
        options.insert(options.end(), {19, 20});
        s_.camera_key = s_.body_key = kStanding;
        break;
    case m_main:
        banner_ = 2;
        stack_.assign(1, m_main);
        s_.camera_key = s_.body_key = kStanding;
        break;
    case m_style:
        gesture_slots_ = s_.record.gestures;
        gesture_list_.clear();
        for (int g = 0; g < 37; ++g) gesture_list_.push_back(g); // unlocked gestures (every gesture: HOST unlock policy)
        break;
    case m_wear_styles: {
        options.clear();
        const Part* cur = current_part_ >= 0 ? &db.parts[static_cast<std::size_t>(current_part_)] : nullptr;
        if (cur && cur->flag(is_colourizable)) options.push_back(98);
        if (cur && cur->slot != skate_board && wear_alternates(current_part_).size() > 1) {
            const auto alts = wear_alternates(current_part_);
            wear_index_ = static_cast<int>(std::find(alts.begin(), alts.end(), installed(cur->slot)) - alts.begin());
            if (wear_index_ >= static_cast<int>(alts.size())) wear_index_ = 0;
            options.push_back(99);
        }
        if (cur && cur->flag(is_logoable)) { // add graphic (shirt: the location first), then always remove graphic
            options.push_back(cur->slot == outer_torso ? 100 : 103);
            options.push_back(104);
        }
        break;
    }
    case m_part_thumbs: {
        update_parts_list();
        int slot = -1;
        for (int sl = 0; sl < slot_count; ++sl) if (filter_slot(part_filter_, sl)) slot = sl;
        if (slot >= 0) {
            const int worn = installed(slot);
            const auto at = std::find(parts_.begin(), parts_.end(), worn);
            const bool nullable = slot == hat || slot == glasses || slot == wrist_item || slot == accessory || slot == jewellery || slot == piercings ||
                                  slot == sock || slot == belt; // CASAssembler::IsNullablePartSlot 0x82541008 (I until the spec)
            if (at != parts_.end()) { parts_.erase(at); parts_.insert(parts_.begin(), worn); } // the worn part first
            if (nullable) parts_.insert(parts_.begin(), kRemove);
        }
        { // ==== DLC ==== what the list holds (scripted checks): DLC parts and the PORT POLICY code-gated ones, by list position
            std::ostringstream dlc, code;
            std::size_t n_dlc = 0, n_code = 0, n_locked = 0, n_new = 0;
            for (std::size_t k = 0; k < parts_.size(); ++k) {
                if (parts_[k] < 0) continue;
                const auto& p = s_.parts.parts[static_cast<std::size_t>(parts_[k])];
                n_locked += s_.locked(p);
                n_new += s_.is_new(p);
                if (!s_.parts.text(p, dlc_id).empty()) { if (n_dlc++ < 12) dlc << ' ' << k; }
                if (port_code_gated_unlock(s_.parts.text(p, sponsor_unlock))) {
                    ++n_code;
                    code << ' ' << k << '=' << s_.parts.text(p, model_name) << '/' << s_.parts.text(p, material_variant_name);
                }
            }
            std::cout << "CAS_LIST " << (thumbs_title_ ? thumbs_title_ : "") << ": " << parts_.size() << " entries; " << n_dlc << " DLC (at" << dlc.str()
                      << (n_dlc > 12 ? " ..." : "") << "); " << n_code << " PORT POLICY code-gated (at" << code.str() << "); " << n_locked << " locked, "
                      << n_new << " new\n";
        }
        preview_pending_ = false;
        preview_timer_ = 0.0;
        break;
    }
    case m_tattoo_categories:
        options.clear(); // option 21 + i per entry of cac_tattoo_category_order "categories"
        if (const auto* order = s_.attrib.find("cac_tattoo_category_order", "default")) {
            const auto list = s_.attrib.field(*order, "categories");
            const int n = list.empty() ? 0 : static_cast<int>(std::count(list.begin(), list.end(), '|')) + 1;
            for (int i = 0; i < n; ++i) options.push_back(21 + i);
        }
        break;
    case m_tattoo_thumbs: { // sub_8253E3D8: the category's tattoos (no user-generated stamps offline), the remove entry first
        const Collection* category = nullptr;
        if (const auto* order = s_.attrib.find("cac_tattoo_category_order", "default")) {
            std::istringstream refs(s_.attrib.field(*order, "categories"));
            int k = 0;
            for (std::string ref; std::getline(refs, ref, '|'); ++k)
                if (k == s_.fe.tattoo_category) category = s_.attrib.find("cac_tattoo_categories", ref.substr(ref.rfind(':') + 1));
        }
        stamps_ = stamp_parts(false, false, true, category);
        stamps_.insert(stamps_.begin(), kRemove);
        // the zone's own camera (cac_stamp_zone Hash_6BCC8ED2FE4DA46F): upper_tattoo / lower_tattoo
        s_.camera_key = s_.fe.tattoo_lower ? 0x369493F5528C6161ull : 0x732BFDDF02869F89ull;
        break;
    }
    case m_tattoo_upper_adjust: case m_tattoo_lower_adjust: case m_shirt_adjust: case m_board_adjust: case m_hat_adjust: {
        // the location's body and camera; a board / hat graphic without a location takes location 0 and its defaults
        const int zone = adjust_zone(menu);
        if ((zone == 3 || zone == 4) && s_.record.locations[static_cast<std::size_t>(zone)] == -1) {
            s_.record.locations[static_cast<std::size_t>(zone)] = 0;
            default_placement(zone);
        }
        show_location(zone);
        break;
    }
    case m_brand_graphics: { // sub_8253E4D8(brand), sorted by MaterialVariantName (comparator 0x82535188)
        stamps_ = stamp_parts(true, false, false, nullptr);
        std::sort(stamps_.begin(), stamps_.end(), [&](int a, int b) {
            return db.text(db.parts[static_cast<std::size_t>(a)], material_variant_name) < db.text(db.parts[static_cast<std::size_t>(b)], material_variant_name);
        });
        break;
    }
    case m_team_graphics: // CASStampHelper::AppendUserGeneratedStamps (none offline) + sub_8253E4D8(team)
        stamps_ = stamp_parts(false, true, false, nullptr);
        break;
    case m_hair: {
        current_part_ = installed(hair);
        part_filter_ = f_hair_style;
        update_parts_list();
        if (s_.record.male) parts_.insert(parts_.begin(), kRemove); // bald
        const auto at = std::find(parts_.begin(), parts_.end(), current_part_);
        selector_index_ = at == parts_.end() ? 0 : static_cast<int>(at - parts_.begin());
        break;
    }
    case m_facial_hair: case m_brow: {
        current_part_ = installed(rostral);
        part_filter_ = menu == m_brow ? f_eyebrow_style : f_facial_hair_style;
        update_parts_list();
        const auto at = std::find(parts_.begin(), parts_.end(), current_part_);
        selector_index_ = at == parts_.end() ? 0 : static_cast<int>(at - parts_.begin());
        break;
    }
    case m_body_shape: {
        current_part_ = installed(arm) >= 0 ? installed(arm) : installed(outer_torso);
        part_filter_ = f_skin_normal;
        update_parts_list();
        const auto at = std::find(parts_.begin(), parts_.end(), current_part_);
        selector_index_ = at == parts_.end() ? 0 : static_cast<int>(at - parts_.begin());
        break;
    }
    case m_slappys:
        menus_[m_filters].options = {105, 106, 107, 108, 109, 110};
        banner_ = 0;
        s_.camera_key = s_.body_key = kStanding;
        break;
    default: break;
    }
    if (old_banner != banner_) queue_state(51);
    queue_state(kMenus[menu].layout);
}

std::string CreateSkaterScreen::item_text(int index) const { // GetItemText 0x825FF018
    const int menu = top();
    if (menu == m_brand_filters) { // the sponsor's halId
        const auto& brands = s_.brands;
        return index >= 0 && static_cast<std::size_t>(index) < brands.size() ? s_.attrib.field(*brands[static_cast<std::size_t>(index)], "halId") : "#";
    }
    const int o = option_at(menu, index);
    if (o == 56) return s_.record.male ? "ID_CAC_CHOOSE_GENDER_MALE" : "ID_CAC_CHOOSE_GENDER_FEMALE";
    if (o >= 49 && o <= 52) { // the gesture rows' title is the gesture of that direction (UpdateGestureButtons)
        const int g = gesture_slots_[static_cast<std::size_t>(o == 49 ? 0 : o == 50 ? 3 : o == 51 ? 2 : 1)];
        return g >= 0 && g < 37 ? CasSession::gestures()[static_cast<std::size_t>(g)].label : "#";
    }
    if (o == 95) return string_value(index);
    return o >= 0 && kOptions[o].title ? kOptions[o].title : "#";
}
std::string CreateSkaterScreen::description(int index) const { // GetDescriptionText 0x825FF160
    const int menu = top();
    if (menu == m_part_thumbs) {
        const int p = index >= 0 && static_cast<std::size_t>(index) < parts_.size() ? parts_[static_cast<std::size_t>(index)] : -1;
        if (p == kRemove) return "ID_CAC_REMOVE_PART";
        if (p < 0) return "#";
        // WearStyleHandler::GetCASPartDescriptionHALID 0x82605528: the first ID_CAC_PART_<MODEL>_<MATERIAL> of the part's wear-style
        // group that is localized, else ID_CAC_COMPONENT_TYPE_<SLOT>
        const auto& part = s_.parts.parts[static_cast<std::size_t>(p)];
        // 0x825FF160: the material id's low word (CACPart +4 -> pMaterialID) of the Holborn long-sleeve tees
        const auto low = part.material.size() >= 8 ? std::strtoul(part.material.substr(part.material.size() - 8).c_str(), nullptr, 16) : 0ul;
        if (low == 1521031ul || low == 132646ul) return "#Bryant";
        const auto upper = [](std::string t) { for (auto& c : t) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); return t; };
        for (const int g : s_.parts.wear_style_parts(part)) {
            const auto& q = s_.parts.parts[static_cast<std::size_t>(g)];
            const auto key = upper("ID_CAC_PART_" + s_.parts.text(q, model_name) + "_" + s_.parts.text(q, material_variant_name));
            if (localize && localize(key) != std::u16string(key.begin(), key.end())) return key;
        }
        return upper(std::string("ID_CAC_COMPONENT_TYPE_") + slot_name(part.slot));
    }
    if (menu == m_tattoo_thumbs) { // the placeholder, else the stamp's mLocalizedID ID_CAC_PART_<MODEL>_<VARIANT> (sub_8253DEA0)
        const int p = index >= 0 && static_cast<std::size_t>(index) < stamps_.size() ? stamps_[static_cast<std::size_t>(index)] : -1;
        if (p < 0) return "ID_CAC_REMOVE_TATTOO";
        const auto& part = s_.parts.parts[static_cast<std::size_t>(p)];
        auto key = "ID_CAC_PART_" + s_.parts.text(part, model_name) + "_" + s_.parts.text(part, material_variant_name);
        for (auto& c : key) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return key;
    }
    if (menu == m_brand_graphics || menu == m_team_graphics) return "ID_CUSTOM_LOGO"; // every entry (0x825FF160)
    const int o = option_at(menu, index);
    return o >= 0 && kOptions[o].desc ? kOptions[o].desc : "#";
}
std::string CreateSkaterScreen::option_type(int index) const { // GetOptionType 0x825FF4C8
    const int menu = top();
    if (menu == m_part_thumbs) {
        const int p = index >= 0 && static_cast<std::size_t>(index) < parts_.size() ? parts_[static_cast<std::size_t>(index)] : -1;
        return p == kRemove ? "none" : part_status(p);
    }
    if (menu == m_tattoo_thumbs || menu == m_brand_graphics || menu == m_team_graphics) return "none";
    const int o = option_at(menu, index);
    return o >= 0 ? kOptions[o].type : "";
}
std::string CreateSkaterScreen::thumbnail(int index) const { // GetThumbnailFileName 0x825FF7D0 / GetThumbnailPath 0x82604958
    if (stamp_menu(top())) { // a stamp: "fe/cas/logos/logo_object_%s" (0x8223AE60) with its MaterialVariantName
        const int p = index >= 0 && static_cast<std::size_t>(index) < stamps_.size() ? stamps_[static_cast<std::size_t>(index)] : -1;
        if (p == kRemove) return "fe\\cas\\general\\remove";
        return p < 0 ? "no_image" : "fe/cas/logos/logo_object_" + s_.parts.text(s_.parts.parts[static_cast<std::size_t>(p)], material_variant_name);
    }
    if (top() != m_part_thumbs) return "no_image";
    const int p = index >= 0 && static_cast<std::size_t>(index) < parts_.size() ? parts_[static_cast<std::size_t>(index)] : -1;
    if (p == kRemove) return "fe\\cas\\general\\remove";
    if (p < 0) return "no_image";
    auto t = s_.parts.parts[static_cast<std::size_t>(p)].thumbnail;
    if (t.starts_with("*/")) t = (s_.record.male ? "male" : "female") + t.substr(1);
    std::replace(t.begin(), t.end(), '/', '\\');
    return "fe\\cas\\" + t;
}
int CreateSkaterScreen::colour_slot(int option) const { // sub_82603E98: option -> COLOURIZED_SLOT
    switch (option) {
    case 62: return 2; // skin
    case 66: return 1; // hair
    case 68: return 8; // facial hair
    case 76: return 6; // eye
    case 98: {         // CASColourHelper::GetColourSlotForPartSlot
        if (current_part_ < 0) return -1;
        const int slot = s_.parts.parts[static_cast<std::size_t>(current_part_)].slot;
        return slot == hat ? 0 : slot == outer_torso ? 9 : slot == sock ? 10 : slot == skate_board ? 11 : slot == pants ? 12 : -1;
    }
    default: return -1;
    }
}
int CreateSkaterScreen::colour_index(int option) const { // GetColourIndex 0x82603F38
    const int slot = colour_slot(option);
    if (slot < 0) return 0;
    const auto colours = s_.colours_for_zone(slot);
    const auto& chosen = s_.record.colours[static_cast<std::size_t>(slot)];
    for (std::size_t i = 0; i < colours.size(); ++i) if (colours[i].name == chosen) return static_cast<int>(i);
    return 0;
}
float CreateSkaterScreen::morph_value(int zone) const { // CASMorphParams::Normalize: (v - min) / (max - min)
    for (const auto* m : s_.attrib.of_class("cac_morph_params")) {
        if (m->parent.empty() || std::atoi(s_.attrib.field(*m, kMorphZone).c_str()) != zone) continue;
        const float lo = field_float(s_.attrib, *m, kMorphMin), hi = field_float(s_.attrib, *m, kMorphMax, 1.f);
        return hi > lo ? std::clamp((s_.record.morphs[static_cast<std::size_t>(zone)] - lo) / (hi - lo), 0.f, 1.f) : 0.f;
    }
    return 0.f;
}
void CreateSkaterScreen::apply_morph(int zone, float normalized) { // CASSimManager::ApplyMorph 0x82536B10
    for (const auto* m : s_.attrib.of_class("cac_morph_params")) {
        if (m->parent.empty() || std::atoi(s_.attrib.field(*m, kMorphZone).c_str()) != zone) continue;
        const float lo = field_float(s_.attrib, *m, kMorphMin), hi = field_float(s_.attrib, *m, kMorphMax, 1.f);
        s_.record.morphs[static_cast<std::size_t>(zone)] = lo + std::clamp(normalized, 0.f, 1.f) * (hi - lo);
        changed(true, false); // the pres side moves the live blend weights (0xDD61B118), no reassembly
        return;
    }
}
int CreateSkaterScreen::integer_value(int index) const { // GetIntegerValue 0x825FFB18 (morph layout only)
    const int menu = top();
    if (kMenus[menu].layout != 3) return 0;
    const int o = option_at(menu, index);
    if (o == 47) return static_cast<int>(std::floor(s_.record.truck * 10.f + .5f));
    if (o == 48) return static_cast<int>(std::floor(s_.record.wheel * 10.f + .5f));
    if (o < 0) return 0;
    if (std::string_view(kOptions[o].type) == "morph") {
        const auto* m = s_.attrib.by_key("cac_morph_params", kOptions[o].morph_key);
        if (!m) return 0;
        const int zone = std::atoi(s_.attrib.field(*m, kMorphZone).c_str());
        float v = morph_value(zone);
        if (o == 64) v = std::clamp(.5f * morph_value(0) + .5f * (1.f - morph_value(1)), 0.f, 1.f); // 0x825FB490: fat above, thin below the middle (I: combined)
        return static_cast<int>(std::floor(v * 122.f + .5f));
    }
    if (std::string_view(kOptions[o].type) == "color") return colour_index(o);
    return 0;
}
std::string CreateSkaterScreen::string_value(int index) const { // GetStringValue 0x825FFE08
    const int o = option_at(top(), index);
    const auto& db = s_.parts;
    const auto list_part = [&]() -> int {
        return selector_index_ >= 0 && static_cast<std::size_t>(selector_index_) < parts_.size() ? parts_[static_cast<std::size_t>(selector_index_)] : -1;
    };
    switch (o) {
    case 47: return s_.record.truck < .35f ? "ID_CAC_EDIT_TRUCKS_LOOSE" : s_.record.truck <= .75f ? "ID_CAC_EDIT_TRUCKS_MEDIUM" : "ID_CAC_EDIT_TRUCKS_TIGHT";
    case 48: return s_.record.wheel < .35f ? "ID_CAC_EDIT_WHEELS_SOFT" : s_.record.wheel <= .75f ? "ID_CAC_EDIT_WHEELS_MEDIUM" : "ID_CAC_EDIT_WHEELS_HARD";
    case 49: case 50: case 51: case 52: {
        const int g = gesture_slots_[static_cast<std::size_t>(o == 49 ? 0 : o == 50 ? 3 : o == 51 ? 2 : 1)];
        return g >= 0 && g < 37 ? CasSession::gestures()[static_cast<std::size_t>(g)].label : "#";
    }
    case 53: { static constexpr std::array<const char*, 4> k{"ID_CAC_LABEL_POSTURE_1", "ID_CAC_LABEL_POSTURE_2", "ID_CAC_LABEL_POSTURE_3", "ID_CAC_LABEL_POSTURE_4"};
               return s_.record.posture >= 0 && s_.record.posture < 4 ? k[static_cast<std::size_t>(s_.record.posture)] : "#"; }
    case 54: { static constexpr std::array<const char*, 4> k{"ID_CAC_LABEL_STYLE_NORMAL", "ID_CAC_LABEL_STYLE_LOOSE", "ID_CAC_LABEL_STYLE_GONZO", "ID_CAC_LABEL_STYLE_AGGRESSIVE"};
               return s_.record.style >= 0 && s_.record.style < 4 ? k[static_cast<std::size_t>(s_.record.style)] : "#"; }
    case 55: return s_.record.stance != 0 ? "ID_CAC_STANCE_REGULAR" : "ID_CAC_STANCE_GOOFY";
    case 63: { const int p = list_part(); if (p < 0) return "#SkinToneNotTaggedError";
               const auto& v = db.text(db.parts[static_cast<std::size_t>(p)], skin_normal); return v.empty() ? "#SkinToneNotTaggedError" : halify("ID_CAC_SKINTONE_" + v); }
    case 65: { const int p = list_part(); if (p == kRemove) return "ID_CAC_HAIRSTYLE_BALD"; if (p < 0) return "#";
               return halify("ID_CAC_HAIRSTYLE_" + db.text(db.parts[static_cast<std::size_t>(p)], hair_style)); }
    case 67: { const int p = list_part(); if (p < 0) return "#FacialHairStyleNotTaggedError";
               const auto& v = db.text(db.parts[static_cast<std::size_t>(p)], facial_hair_style); return v.empty() ? "#FacialHairStyleNotTaggedError" : halify("ID_CAC_FACIAL_HAIR_" + v); }
    case 80: { const int p = list_part(); if (p < 0) return "#BrowStyleNotTaggedError";
               const auto& v = db.text(db.parts[static_cast<std::size_t>(p)], eyebrow_style); return v.empty() ? "#BrowStyleNotTaggedError" : halify("ID_CAC_EYEBROW_" + v); }
    case 95: // the current preset's title (number 0: custom)
        for (const auto* p : presets())
            if ((preset_male(*p) == s_.record.male || preset_number(*p) == 0) && preset_number(*p) == preset_) return s_.attrib.field(*p, "Hash_D0D7CE67D4A27FD6");
        return "ID_CAC_PRESET_CUSTOM";
    case 99: return "ID_CAC_WEAR_STYLE_OPTION_" + std::to_string(wear_index_ + 1);
    default: return "#";
    }
}

void CreateSkaterScreen::wear(int part) { // CASSimManager::WearPart 0x825375C0: the record takes it, Correct sorts the rest
    if (part < 0) return;
    const auto& p = s_.parts.parts[static_cast<std::size_t>(part)];
    s_.record.installed[static_cast<std::size_t>(p.slot)] = part;
    if (p.slot == outer_torso) s_.record.topless = false; // Customizations isTopless (+112)
    s_.preview = -1;
    changed();
}
void CreateSkaterScreen::remove(int slot, bool discard) { // CASSimManager::RemovePart 0x825377E0
    auto& rec = s_.record;
    const Assembler a{s_.parts};
    if (discard && slot == hair) // bald: the head without a hairline shadow
        if (const Part* r = a.part(rec.installed[rostral]))
            rec.installed[rostral] = a.find_rostral(r->fields[gender], r->fields[skin_tone], s_.parts.index("0"), r->fields[hairline_shadow_colour], r->fields[facial_hair_style], r->fields[eyebrow_style], false);
    rec.installed[static_cast<std::size_t>(slot)] = -1;
    if (!nullable_slot(slot)) { // a default (or the undo point's) part
        int id = -1;
        if (slot == outer_torso) { // bare torso: the first skinned torso of the skater's gender, in the arm's tone / body
            const Part* ref = a.part(rec.installed[arm]);
            if (!ref) ref = a.part(s_.undo.installed[outer_torso]);
            if (ref)
                for (const int i : s_.parts.by_slot[outer_torso]) {
                    const auto& p = s_.parts.parts[static_cast<std::size_t>(i)];
                    if (p.flag(is_skinned) && p.fields[gender] == ref->fields[gender]) { id = a.alternate_skin(i, ref->fields[skin_tone], ref->fields[skin_normal]); break; }
                }
        } else id = a.default_part(slot, rec.male);
        if (id < 0) id = s_.undo.installed[static_cast<std::size_t>(slot)];
        rec.installed[static_cast<std::size_t>(slot)] = id;
    }
    if (slot == outer_torso) rec.topless = true; // Customizations isTopless (+112)
    s_.preview = -1;
    changed();
}

void CreateSkaterScreen::step_value(int o, int dir) { // ReceiveInput 0x825FC7E8, left / right on value rows
    auto& r = s_.record;
    const auto cycle_list = [&](bool remove_allowed, int slot) {
        if (parts_.empty()) return;
        const int n = static_cast<int>(parts_.size());
        selector_index_ = ((selector_index_ + dir) % n + n) % n;
        const int p = parts_[static_cast<std::size_t>(selector_index_)];
        if (p == kRemove && remove_allowed) remove(slot, true);
        else if (p >= 0) { wear(p); current_part_ = p; }
    };
    switch (o) {
    case 47: r.truck = std::clamp(r.truck + .1f * static_cast<float>(dir), 0.f, 1.f); changed(false); break;
    case 48: r.wheel = std::clamp(r.wheel + .1f * static_cast<float>(dir), 0.f, 1.f); changed(false); break;
    case 49: case 50: case 51: case 52: {
        auto& slot = gesture_slots_[static_cast<std::size_t>(o == 49 ? 0 : o == 50 ? 3 : o == 51 ? 2 : 1)];
        if (gesture_list_.empty()) break;
        auto at = std::find(gesture_list_.begin(), gesture_list_.end(), slot);
        int i = at == gesture_list_.end() ? 0 : static_cast<int>(at - gesture_list_.begin());
        const int n = static_cast<int>(gesture_list_.size());
        i = ((i + dir) % n + n) % n;
        slot = gesture_list_[static_cast<std::size_t>(i)];
        s_.gesture_request = slot; // PlayGestureAnimation
        break;
    }
    case 53: r.posture = ((r.posture + dir) % 4 + 4) % 4; changed(false); break; // posture (sub_82539688 re-poses)
    case 54: r.style = ((r.style + dir) % 4 + 4) % 4; changed(false); break;
    case 55: r.stance = r.stance == 0 ? 1 : 0; changed(false); break;
    case 63: cycle_list(false, -1); break;                 // skin tone (SetSkinNormal)
    case 65: cycle_list(true, hair); break;                // hair style (bald removes the hair)
    case 67: case 80: cycle_list(false, -1); break;        // facial hair / brow style: another head
    case 95: { // facial presets (ReceiveInput 0x825FD3BC..5E0): preset numbers 0..the gender's highest, wrapping both ways
        // (left from 0 -> the highest, mr r29,r28 at 0x825FD478; right from the highest -> 0); 0 (custom) restores the undo point
        int highest = 0;
        for (const auto* p : presets()) if (preset_male(*p) == r.male) highest = std::max(highest, preset_number(*p));
        const int next = preset_ + dir < 0 ? highest : preset_ + dir > highest ? 0 : preset_ + dir;
        preset_ = next;
        if (next == 0) { // RestoreToLastUndoPoint (parts and colours; the morphs stay)
            r.installed = s_.undo.installed;
            r.colours = s_.undo.colours;
            s_.preview = -1;
            changed();
            break;
        }
        const Collection* preset = nullptr;
        for (const auto* p : presets()) if ((preset_male(*p) == r.male || preset_number(*p) == 0) && preset_number(*p) == next) { preset = p; break; }
        if (!preset) break;
        // sub_82604208: Hash_9FC1E6E6BACC7ECB (cac_morph_params ref, normalized value bits) per morph, global_fat / global_thin
        // skipped; then Hash_08C2C7A755AF4140 (cac_colour_zone ref, cac_colour ref) pairs through SetColourForZone
        const auto refs = [&](std::string_view field) {
            std::vector<std::vector<std::uint32_t>> out;
            std::istringstream items(s_.attrib.field(*preset, field));
            for (std::string item; std::getline(items, item, '|');) {
                auto& w = out.emplace_back();
                std::istringstream ws(item);
                for (std::string x; std::getline(ws, x, ',');) w.push_back(static_cast<std::uint32_t>(std::strtoul(x.c_str(), nullptr, 10)));
            }
            return out;
        };
        const auto key = [](const std::vector<std::uint32_t>& w, std::size_t at) { return (static_cast<std::uint64_t>(w[at]) << 32) | w[at + 1]; };
        for (const auto& w : refs("Hash_9FC1E6E6BACC7ECB")) {
            if (w.size() < 7) continue;
            const auto* m = s_.attrib.by_key("cac_morph_params", key(w, 2));
            if (!m || m->name == "global_fat" || m->name == "global_thin") continue;
            float v;
            std::memcpy(&v, &w[6], 4);
            apply_morph(std::atoi(s_.attrib.field(*m, kMorphZone).c_str()), v);
        }
        for (const auto& w : refs("Hash_08C2C7A755AF4140")) {
            if (w.size() < 12) continue;
            const auto* zone = s_.attrib.by_key("cac_colour_zone", key(w, 2));
            const auto* colour = s_.attrib.by_key("cac_colour", key(w, 8));
            if (zone && colour) s_.set_colour(std::atoi(s_.attrib.field(*zone, kZoneSlot).c_str()), colour->name);
        }
        changed();
        break;
    }
    case 99: { // wear styles: the next alternate of the edited part
        const auto alts = wear_alternates(current_part_);
        if (alts.empty()) break;
        const int n = static_cast<int>(alts.size());
        wear_index_ = ((wear_index_ + dir) % n + n) % n;
        wear(alts[static_cast<std::size_t>(wear_index_)]);
        break;
    }
    default:
        if (o >= 0 && std::string_view(kOptions[o].type) == "color") { // clamped, not wrapped
            const int slot = colour_slot(o);
            const auto colours = s_.colours_for_zone(slot);
            if (slot < 0 || colours.empty()) break;
            const int i = std::clamp(colour_index(o) + dir, 0, static_cast<int>(colours.size()) - 1);
            s_.set_colour(slot, colours[static_cast<std::size_t>(i)].name);
            changed();
        }
        break;
    }
    queue_state(50); // the movie's UpdateItemValue
}

void CreateSkaterScreen::select(int index) { // OnMenuSelect 0x825FE3C0
    const int menu = top();
    const int o = option_at(menu, index);
    if ((kMenus[menu].layout == 2 || kMenus[menu].layout == 3) && o != 47 && o != 48) play_sound("FE sound 0xEA167A71"); // (a list's picker plays its own)
    menus_[static_cast<std::size_t>(menu)].current = index;
    if (menu == m_filters && o >= 105 && o <= 110 && kOptions[o].sub < 0) { extra_filter_ = kOptions[o].filter; pop(); return; }
    if (menu == m_brand_filters) { // 0x825FE4EC: the brand filter takes the sponsor's name, then PopToScreenState(part thumbnails)
        if (index >= 0 && static_cast<std::size_t>(index) < s_.brands.size()) {
            s_.fe.brand = s_.parts.index(s_.attrib.field(*s_.brands[static_cast<std::size_t>(index)], "name"));
            extra_filter_ = f_brands;
        }
        pop_to(m_part_thumbs);
        return;
    }
    if (menu == m_tattoo_categories) { s_.fe.tattoo_category = index; push(m_tattoo_thumbs); return; }
    if ((menu == m_tattoo_upper && o >= 27 && o <= 30) || (menu == m_tattoo_lower && (o == 31 || o == 32))) {
        // a tattoo already placed there asks first (ID_CAC_UPPER / LOWER_TATTOO_CHANGE_CONFIRMATION, YES = index 0)
        const bool lower = menu == m_tattoo_lower;
        if (s_.record.locations[lower ? 2 : 1] == -1) { begin_tattoo(lower, o); return; }
        show_popup(Popup{"ID_COMMON_WARNING_TITLE", lower ? "ID_CAC_LOWER_TATTOO_CHANGE_CONFIRMATION" : "ID_CAC_UPPER_TATTOO_CHANGE_CONFIRMATION",
                         {"ID_COMMON_YES", "ID_COMMON_NO"}, [this, lower, o](int choice) { if (choice == 0) begin_tattoo(lower, o); }});
        return;
    }
    if (menu == m_shirt_location && o >= 111 && o <= 114) { // the shirt graphic's location with its table defaults, then Graphic Categories
        s_.record.locations[0] = o - 111;
        default_placement(0);
        show_location(0);
        push(m_graphic_categories);
        return;
    }
    if (menu == m_graphic_categories && current_part_ >= 0) // rows 101 / 102: the first cac_stamp_zone of the edited part's slot
        s_.fe.stamp_zone = kKeyZone[std::max(0, stamp_key_of_slot(s_.parts.parts[static_cast<std::size_t>(current_part_)].slot))];
    if (o == 56) { // Gender: ID_CAC_GENDERSWITCH_CONFIRMATION, then CASSimManager::SwitchGender
        show_popup(Popup{"ID_COMMON_WARNING_TITLE", "ID_CAC_GENDERSWITCH_CONFIRMATION", {"ID_COMMON_YES", "ID_COMMON_NO"}, [this](int choice) {
            if (choice != 0) return;
            // ==== gender switch ==== CASSwitchGenderOperation's record step 0x82546418 (RECOVERED, research/BUGFIX_NOV20.md 5):
            // StoreCurrentOutfitInCloset(male ? 0 : 1); the other gender's closet outfit back (SwitchToOutfit) when it holds one,
            // else CASPlayerInitializer::InitializePlayer 0x8253D470 for that gender (GetDefaultPartID for every slot - the board
            // too -, every colour zone at its default, the authored morphs, truck / wheel 0.7), stored in its slot. So the skin
            // colour, the board and the clothes change with the gender, and switching back gives the first outfit again.
            auto& rec = s_.record;
            const std::size_t from = rec.male ? 0 : 1, to = 1 - from;
            s_.closet[from] = rec;
            const bool male = !rec.male;
            s_.load_closet(); // ==== closet ==== (HOST) an entry this session does not hold yet, from the player's save folder
            if (const auto& stored = s_.closet[to]) { // SwitchToOutfit: the outfit's look; truck / wheel / gestures / posture stay
                rec.installed = stored->installed;
                rec.colours = stored->colours;
                rec.morphs = stored->morphs;
                rec.body = stored->body;
                rec.stamps = stored->stamps;
                rec.locations = stored->locations;
                rec.placements = stored->placements;
                rec.topless = stored->topless;
                rec.stance = stored->stance;
                rec.style = stored->style;
                rec.male = male;
            } else {
                rec.male = male;
                const Assembler a{s_.parts};
                for (int slot = 0; slot < slot_count; ++slot) rec.installed[static_cast<std::size_t>(slot)] = a.default_part(slot, male);
                for (std::size_t c = 0; c < rec.colours.size(); ++c) rec.colours[c] = s_.default_colour(static_cast<int>(c)); // each zone's default
                rec.morphs = s_.default_morphs;
                rec.truck = rec.wheel = .7f;
                rec.stamps.clear(); // I: a new player carries no stamps
                rec.locations.fill(-1);
                rec.topless = false;
                rec.body = "average";
                if (const int arm_part = rec.installed[arm]; arm_part >= 0) { // the body name SetSkinNormal keeps (ensure_loaded's rule)
                    const auto& body = s_.parts.text(s_.parts.parts[static_cast<std::size_t>(arm_part)], skin_normal);
                    if (!body.empty()) rec.body = body;
                }
                s_.closet[to] = rec;
            }
            s_.preview = -1;
            changed();
            set_screen_state(top());
        }});
        return;
    }
    if (o == 96) { s_.record.installed = s_.undo.installed; s_.record.colours = s_.undo.colours; s_.preview = -1; changed(); set_screen_state(menu); return; } // RestoreToLastUndoPoint
    if (o == 97) { s_.record.morphs = s_.morph_undo; changed(true, false); set_screen_state(menu); return; } // RestoreMorphsToLastUndoPoint
    if (o == 104) { // remove graphic: the location cleared, the sentinel placement, RemoveStamp, then back to Merchandise
        const int key = current_part_ >= 0 ? stamp_key_of_slot(s_.parts.parts[static_cast<std::size_t>(current_part_)].slot) : -1;
        if (key >= 0 && key <= 2) {
            s_.record.locations[static_cast<std::size_t>(kKeyZone[key])] = -1;
            set_placement(kKeyZone[key], kNoPlacement);
            s_.record.remove_stamp(key);
            changed();
        }
        pop_to(m_slappys);
        return;
    }
    if (o >= 0 && kOptions[o].sub >= 0) {
        if (kOptions[o].sub == m_part_thumbs) {
            part_filter_ = kOptions[o].filter;
            thumbs_title_ = kOptions[o].title;
            if (kOptions[o].camera_key) s_.camera_key = kOptions[o].camera_key;
            if (kOptions[o].body_key) s_.body_key = kOptions[o].body_key;
        } else {
            if (kOptions[o].camera_key) s_.camera_key = kOptions[o].camera_key;
            if (kOptions[o].body_key) s_.body_key = kOptions[o].body_key;
        }
        if (menu == m_body_mods || menu == m_main) { s_.undo = s_.record; s_.morph_undo = s_.record.morphs; } // the undo point
        push(kOptions[o].sub);
        return;
    }
    // A on a value / morph menu accepts it (the end of OnMenuSelect): back to the menu above
    switch (menu) {
    case m_style: s_.record.gestures = gesture_slots_; changed(false); back(); return;
    case m_skin: case m_body_shape: case m_hair: case m_facial_hair: case m_presets: pop_to(m_body_mods); return;
    case m_eyes: case m_brow: case m_nose: case m_jaw: case m_mouth: case m_chin: pop_to(m_face_mod); return;
    case m_wear_styles: pop_to(m_slappys); return;
    default: return;
    }
}
void CreateSkaterScreen::select_thumbnail(int index) { // CAC_OnThumbnailSelect 0x825FD9F0
    const bool refused = option_type(index) == "locked"; // (what is worn stays open: GetPartStatus)
    play_sound(refused ? "FE sound 0x2F2CAED4" : "FE sound 0xEA167A71");
    if (refused) return;
    if (stamp_menu(top())) { // a stamp: ApplyStamp (the character reloads), then the op-completion handler sub_825FAAF0
        const int menu = top();
        const int p = index >= 0 && static_cast<std::size_t>(index) < stamps_.size() ? stamps_[static_cast<std::size_t>(index)] : -1;
        auto& r = s_.record;
        const bool lower = s_.fe.tattoo_lower != 0;
        if (p == kRemove) { // the tattoo placeholder: RemoveStamp, location -1 (codes 13 / 14 re-wear), PopToScreenState(Body Mods)
            r.locations[lower ? 2 : 1] = -1;
            r.remove_stamp(lower ? 4 : 3);
            if (s_.fe.shirt_hidden) toggle_shirt();
            if (s_.fe.pants_swapped) toggle_pants();
            changed();
            pop_to(m_body_mods);
            return;
        }
        if (p < 0) return;
        const auto& stamp = s_.parts.parts[static_cast<std::size_t>(p)];
        const int slot = current_part_ >= 0 ? s_.parts.parts[static_cast<std::size_t>(current_part_)].slot : -1;
        const int key = menu == m_tattoo_thumbs ? (lower ? 4 : 3) : stamp_key_of_slot(slot);
        if (key < 0) return;
        r.set_stamp(key, s_.parts.text(stamp, material_variant_name), stamp.material);
        changed();
        if (menu == m_tattoo_thumbs) { default_placement(lower ? 2 : 1); push(lower ? m_tattoo_lower_adjust : m_tattoo_upper_adjust); } // codes 10 / 9
        else if (slot == skate_board) push(m_board_adjust); // code 11
        else if (slot == hat) push(m_hat_adjust);           // code 12
        else if (slot == outer_torso) push(m_shirt_adjust); // code 8
        return;
    }
    if (top() != m_part_thumbs) return;
    const int p = index >= 0 && static_cast<std::size_t>(index) < parts_.size() ? parts_[static_cast<std::size_t>(index)] : -1;
    if (p == kRemove) {
        for (int slot = 0; slot < slot_count; ++slot) if (filter_slot(part_filter_, slot)) remove(slot, false);
        pop_to(m_slappys);
        return;
    }
    if (p < 0) return;
    const auto& part = s_.parts.parts[static_cast<std::size_t>(p)];
    wear(p);
    current_part_ = p;
    // a colourizable, logoable or multi-style part opens Edit Clothing; anything else returns to Merchandise
    if (part.flag(is_colourizable) || part.flag(is_logoable) || wear_alternates(p).size() > 1) { push(m_wear_styles); return; }
    queue_state(53);
    pop_to(m_slappys);
}
int CreateSkaterScreen::adjust_zone(int menu) const {
    return menu == m_shirt_adjust ? 0 : menu == m_tattoo_upper_adjust ? 1 : menu == m_tattoo_lower_adjust ? 2 : menu == m_board_adjust ? 3 : menu == m_hat_adjust ? 4 : -1;
}
void CreateSkaterScreen::begin_tattoo(bool lower, int option) { // sub_825FE0E0 (upper) / sub_825FE280 (lower)
    auto& r = s_.record;
    const int zone = lower ? 2 : 1;
    s_.fe.tattoo_lower = lower ? 1 : 0;
    s_.fe.stamp_zone = zone; // tattooupper 0x48A4C0A51F96FF17 / tattoolower 0xB1FDC7DC52BFA174
    current_part_ = r.installed[static_cast<std::size_t>(lower ? leg : r.topless ? outer_torso : arm)];
    r.locations[static_cast<std::size_t>(zone)] = lower ? (option == 31 ? 0 : 1) : option - 27;
    set_placement(zone, kNoPlacement);
    show_location(zone);
    if (lower ? !s_.fe.pants_swapped : !s_.fe.shirt_hidden) { if (lower) toggle_pants(); else toggle_shirt(); }
    push(m_tattoo_categories);
}
void CreateSkaterScreen::show_location(int zone) { // body (sub_82539688 + turntable reset) and camera for the zone's location
    const int loc = s_.record.locations[static_cast<std::size_t>(zone)];
    if (loc < 0 || loc > 3 || !kStampCamera[zone][loc]) return;
    s_.body_key = kStampBody[zone][loc];
    s_.camera_key = kStampCamera[zone][loc];
    s_.rotation = 0.f;
}
void CreateSkaterScreen::set_placement(int zone, const std::array<float, 4>& placement) { // sub_82536FA0 (+ cMsgPresCASGraphicAdjust)
    s_.record.placements[static_cast<std::size_t>(zone)] = placement;
    changed(false); // live: the set draws the zone's i_customGraphic from the record each frame (no rebuild), as TU3 does
}
void CreateSkaterScreen::default_placement(int zone) {
    const int loc = s_.record.locations[static_cast<std::size_t>(zone)];
    const int region = loc >= 0 && loc < 4 ? kStampRegion[zone][loc] : -1;
    if (region >= 0) set_placement(zone, kStampDefault[region][s_.record.male ? 0 : 1]);
}
void CreateSkaterScreen::adjust_stamp(int zone, int axis, float delta) { // sub_82536C40 -> 0x82C2E698
    auto& r = s_.record;
    const int loc = r.locations[static_cast<std::size_t>(zone)];
    const int region = loc >= 0 && loc < 4 ? kStampRegion[zone][loc] : -1;
    if (region < 0) return;
    // the stamped body part supplies the allowed rectangle; an upper tattoo moves only on the arms or with the torso bare
    if (zone == 1 && !(r.topless || loc >= 2)) return;
    const int target = r.installed[static_cast<std::size_t>(zone == 0 ? outer_torso : zone == 1 ? (r.topless ? outer_torso : arm) : zone == 2 ? leg : zone == 3 ? skate_board : hat)];
    if (target < 0) return;
    const int q = region <= 3 ? 0 : region <= 5 ? 1 : region <= 8 ? 2 : 3; // StampUVConstraintQ1..Q4
    const auto& uv = s_.parts.parts[static_cast<std::size_t>(target)].stamp[static_cast<std::size_t>(1 + q)];
    static constexpr std::array<float, 4> kQuadrant[4] = {{.5f, 0.f, 0.f, .5f}, {.5f, 0.f, .5f, 1.f}, {1.f, .5f, 0.f, .5f}, {1.f, .5f, .5f, 1.f}};
    const bool unset = uv[0] == 0.f && uv[1] == 0.f && uv[2] == 0.f && uv[3] == 0.f;
    const std::array<float, 4> rect = unset ? kQuadrant[q] : std::array<float, 4>{1.f - uv[1], 1.f - uv[0], uv[2], uv[3]}; // (f2, f3, f4, f5)
    // the stamp's StampBorderConstraint (its Misc part, by MaterialVariantName); default (1, 0, 0, 1)
    std::array<float, 4> border{1.f, 0.f, 0.f, 1.f};
    static constexpr int kZoneKey[5] = {1, 3, 4, 2, 0};
    if (const auto* st = r.stamp(kZoneKey[zone]))
        for (const int i : s_.parts.by_slot[misc])
            if (s_.parts.text(s_.parts.parts[static_cast<std::size_t>(i)], material_variant_name) == st->path) {
                const auto& b = s_.parts.parts[static_cast<std::size_t>(i)].stamp[0];
                if (b[0] != 0.f || b[1] != 0.f || b[2] != 0.f || b[3] != 0.f) border = b;
                break;
            }
    // 0x82C2E3A8 maps chart UV to stamp UV: U = s (c u - n v) + .5, V = 2s (n u + c v) + .5 with u = x + tx - .5, v = y + ty - .5;
    // the fit test 0x82C2EBD8 takes the border corners back into the chart: x in [f4, f5], y in [f3, f2]
    const auto corners = [&](const std::array<float, 4>& p, std::array<float, 4>& x, std::array<float, 4>& y) {
        const float c = std::cos(p[0]), n = std::sin(p[0]);
        const float us[4] = {border[3], border[2], border[2], border[3]}, vs[4] = {border[0], border[0], border[1], border[1]};
        for (int k = 0; k < 4; ++k) {
            const float a = (us[k] - .5f) / p[1], b = (vs[k] - .5f) / (2.f * p[1]);
            x[static_cast<std::size_t>(k)] = (c * a + n * b) - p[2] + .5f;
            y[static_cast<std::size_t>(k)] = (-n * a + c * b) - p[3] + .5f;
        }
    };
    const auto fits = [&](const std::array<float, 4>& p) {
        std::array<float, 4> x{}, y{};
        corners(p, x, y);
        for (int k = 0; k < 4; ++k) if (x[static_cast<std::size_t>(k)] < rect[2] || x[static_cast<std::size_t>(k)] > rect[3] || y[static_cast<std::size_t>(k)] < rect[1] || y[static_cast<std::size_t>(k)] > rect[0]) return false;
        return true;
    };
    auto p = r.placements[static_cast<std::size_t>(zone)];
    if (axis >= 0 && axis <= 3) p[static_cast<std::size_t>(axis)] += delta;
    if (axis == 1 && p[1] > 15.f) p[1] = 15.f;
    if (!fits(p)) { // push the translation back inside by the overshoot + 0.001 (X, then Y), then grow Scale x1.001 until it fits
        std::array<float, 4> x{}, y{};
        corners(p, x, y);
        const auto [x0, x1] = std::minmax_element(x.begin(), x.end());
        if (*x0 < rect[2] && *x1 <= rect[3]) p[2] -= rect[2] - *x0 + .001f; // (I: the sign bookkeeping of 0x82C2E698)
        else if (*x1 > rect[3] && *x0 >= rect[2]) p[2] += *x1 - rect[3] + .001f;
        corners(p, x, y);
        const auto [y0, y1] = std::minmax_element(y.begin(), y.end());
        if (*y0 < rect[1] && *y1 <= rect[0]) p[3] -= rect[1] - *y0 + .001f;
        else if (*y1 > rect[0] && *y0 >= rect[1]) p[3] += *y1 - rect[0] + .001f;
        for (int n = 0; n < 20000 && !fits(p); ++n) p[1] *= 1.001f;
    }
    set_placement(zone, p);
}
void CreateSkaterScreen::toggle_shirt() { // sub_825FB718: take the shirt off for an upper tattoo, or put it (and its graphic) back
    auto& r = s_.record;
    auto& fe = s_.fe;
    if (fe.shirt_hidden) { // code 15 / 16: the saved shirt, its location, placement and graphic
        fe.shirt_hidden = false;
        if (fe.saved_torso >= 0) { r.installed[outer_torso] = fe.saved_torso; r.topless = false; }
        if (fe.saved_shirt_stamp) {
            r.locations[0] = fe.saved_shirt_location;
            r.placements[0] = fe.saved_shirt_placement;
            r.set_stamp(1, fe.saved_shirt_stamp->path, fe.saved_shirt_stamp->material);
            fe.saved_shirt_stamp.reset();
        }
        changed();
        return;
    }
    if (r.topless) return;
    fe.shirt_hidden = true;
    fe.saved_torso = r.installed[outer_torso];
    if (const auto* s = r.stamp(1)) {
        fe.saved_shirt_stamp = *s;
        fe.saved_shirt_location = r.locations[0];
        fe.saved_shirt_placement = r.placements[0];
    }
    remove(outer_torso, false); // RemovePart(23): isTopless
}
void CreateSkaterScreen::toggle_pants() { // sub_825FB8C8: the white retro shorts for a lower tattoo, or the saved pants back
    auto& r = s_.record;
    auto& fe = s_.fe;
    if (fe.pants_swapped) {
        fe.pants_swapped = false;
        if (fe.saved_pants >= 0) r.installed[pants] = fe.saved_pants;
        changed();
        return;
    }
    fe.pants_swapped = true;
    fe.saved_pants = r.installed[pants];
    // the "Male / Female Tattoo Pants" filters (IsTattooViewingChoice) match no shipped part, so TU3 takes its fallback ids
    if (const auto* p = r.male ? s_.parts.find("a0e50e9ccc8ba75b", "00000c7f03e38817") : s_.parts.find("ddc34edd2879190d", "000023ad03e38817"))
        wear(p->index);
}
void CreateSkaterScreen::back() { // 0x825FC768
    play_sound("FE sound 0x4CC8B818");
    if (stack_.size() <= 1) finish();
    else pop();
}
void CreateSkaterScreen::finish() { // Finish 0x82603290: ID_CAC_EXIT_CAC_CONFIRMATION, then save and leave
    show_popup(Popup{"ID_COMMON_WARNING_TITLE", "ID_CAC_EXIT_CAC_CONFIRMATION", {"ID_COMMON_YES", "ID_COMMON_NO"}, [this](int choice) {
        if (choice == 0) save_and_leave();
    }});
}
void CreateSkaterScreen::save_and_leave() {
    save_icon::set_central(true); // FrontEndState_CaC::Shutdown 82603358: FrontEndManager+0x1A0 = 1, the save icon is centred
    s_.save_record();
    s_.preview = -1;
    s_.active = false;
    if (finished) finished();
    close();
}
void CreateSkaterScreen::popup_choice(int option) {
    if (!popup) return;
    auto chosen = std::move(popup->chosen);
    popup.reset();
    if (chosen) chosen(option);
    flush_states();
}
void CreateSkaterScreen::show_popup(Popup p) { // StateManagerFrontEndBase::OpenPopup
    popup = std::move(p);
    events.push_back("CreateSkater: popup " + popup->text);
    if (!popup_screen) return; // no popup movie: A answers the first option, B cancels (on_input)
    popup_screen->description = popup->text;
    popup_screen->options = popup->options;
    popup_screen->chosen = [this](int option) { popup_choice(option < 0 ? 1 : option); };
    popup_screen->open();
}

bool CreateSkaterScreen::on_input(FeInput in) { // ReceiveInput 0x825FC7E8
    if (s_.swapping()) return false; // FE+6144: a swap is pending, every key is taken
    if (popup) {
        if (popup_screen && popup_screen->is_open()) { if (popup_screen->input(in)) popup_screen->close(); }
        else if (in == FeInput::select) popup_choice(0);
        else if (in == FeInput::back) popup_choice(1);
        return false;
    }
    const int menu = top();
    if (const int zone = adjust_zone(menu); zone >= 0) { // the graphic / tattoo adjust screens (ReceiveInput keys 2, 4, 5)
        if (in == FeInput::select) { // A keeps it: Merchandise, or Body Mods with the shirt / pants back on
            if (zone == 1 || zone == 2) {
                pop_to(m_body_mods);
                if (s_.fe.shirt_hidden) toggle_shirt();
                if (s_.fe.pants_swapped) toggle_pants();
            } else pop_to(m_slappys);
            return false;
        }
        if (in == FeInput::legend) { default_placement(zone); return false; } // key 4 (Y, "Reset"): the table default
        if (in == FeInput::option) { if (zone == 1) toggle_shirt(); else if (zone == 2) toggle_pants(); return false; } // key 5 (X)
    }
    if (in == FeInput::back) {
        if (kMenus[menu].b_type >= 1) back(); // B only where the menu shows a B button
        return false;
    }
    if (in == FeInput::left || in == FeInput::right) {
        const int o = option_at(menu, menus_[static_cast<std::size_t>(menu)].current);
        if (kMenus[menu].layout == 2 || kMenus[menu].layout == 3) {
            const auto type = o >= 0 ? std::string_view(kOptions[o].type) : std::string_view();
            if (type != "morph") { step_value(o, in == FeInput::right ? 1 : -1); return false; }
            // morph rows: ReceiveInput leaves them to the movie; OnUpdate moves the value while the stick is held (analog)
        }
    }
    update_input(key_of(in));
    return false;
}
void CreateSkaterScreen::analog(float left_x, float dpad_x, float left_trigger, float right_trigger, float left_y, float right_x,
                                float right_y, float shoulders) { // OnUpdate 0x825FBAE8, once per 60 Hz FE tick (dT 16, no time scaling)
    if (!ready() || popup) return;
    // sub_82536818(0, +-trigger) -> handler 0x8253B618: turn += body rate * value, the rate being the cac_body field read by
    // SetBodyState 0x82532800 (0.1 rad for every body). (HOST, user 2026-12-09: "in edit skater pretty much all the time you can
    // rotate the player, sometimes in ours you cant") The turn comes before the swap check below: every highlight in an item list
    // rebuilds the skater, and it did not turn meanwhile.
    const auto* body = s_.attrib.by_key("cac_body", s_.body_key);
    const float rate = body ? field_float(s_.attrib, *body, "Hash_165367CDE7FF6727", .1f) : .1f;
    if (left_trigger >= .02f) s_.rotation += left_trigger * rate;
    if (right_trigger >= .02f) s_.rotation -= right_trigger * rate;
    if (s_.swapping()) return;
    const int menu = top();
    if (const int zone = adjust_zone(menu); zone >= 0) { // the adjust screens, per frame without dT: LB - RB rotate, L-stick Y
        if (std::abs(shoulders) > .01f) adjust_stamp(zone, 0, shoulders * .01f);   // scale, R-stick translate (sub_82536C40)
        if (std::abs(left_y) > .01f) adjust_stamp(zone, 1, left_y * -.1f);
        if (std::abs(right_x) > .01f) adjust_stamp(zone, 2, right_x * -.005f);
        if (std::abs(right_y) > .01f) adjust_stamp(zone, 3, right_y * .005f);
        return;
    }
    if (kMenus[menu].layout != 3) return;
    const int o = option_at(menu, menus_[static_cast<std::size_t>(menu)].current);
    if (o < 0 || std::string_view(kOptions[o].type) != "morph") return;
    const auto* settings = s_.attrib.find("cac_fe_morph_settings", "default");
    const float threshold = settings ? field_float(s_.attrib, *settings, "Hash_2A501F561E088458", .1f) : .1f;
    const float step = settings ? field_float(s_.attrib, *settings, "Hash_2D4497B70742FD97", .01f) : .01f;
    const int dir = (left_x > threshold || dpad_x > threshold) ? 1 : (left_x < -threshold || dpad_x < -threshold) ? -1 : 0;
    morph_sound_ = dir != 0;
    if (dir == 0) return;
    const auto* m = s_.attrib.by_key("cac_morph_params", kOptions[o].morph_key);
    if (!m) return;
    if (o == 64) { // Body Shape Size (0x825FB5B8): above the middle drives fat, below drives thin
        float v = std::clamp(.5f * morph_value(0) + .5f * (1.f - morph_value(1)), 0.f, 1.f) + static_cast<float>(dir) * step;
        v = std::clamp(v, 0.f, 1.f);
        if (v >= .5f) { apply_morph(1, 0.f); apply_morph(0, std::clamp((v - .5f) * 2.f, 0.f, 1.f)); }
        else { apply_morph(1, std::clamp(-(v * 2.f - 1.f), 0.f, 1.f)); apply_morph(0, 0.f); }
    } else {
        const int zone = std::atoi(s_.attrib.field(*m, kMorphZone).c_str());
        apply_morph(zone, std::clamp(morph_value(zone) + static_cast<float>(dir) * step, 0.f, 1.f));
    }
    queue_state(50);
    flush_states();
}
void CreateSkaterScreen::update(double seconds) {
    RetailScreen::update(seconds);
    if (popup_screen && popup_screen->is_open()) popup_screen->update(seconds);
    if (preview_pending_ && top() == m_part_thumbs) { // OnUpdate: preview the highlighted part after 500 ms
        preview_timer_ += seconds;
        // the 32nd 60 Hz tick (the dT 16 sum first passes 500, cmpwi 500 at 0x825FBDD8); one shot, and dropped while a swap is
        // pending (CASSimManager::PreviewItem)
        if (preview_timer_ > 31.5 / 60.0) preview_pending_ = false;
        if (preview_timer_ > 31.5 / 60.0 && !s_.swapping()) {
            const int p = current_part_;
            // PreviewPart 0x825FEEA0: nothing to preview when the part is (a wear style of) what is worn
            int worn = -1;
            if (p >= 0) worn = s_.record.installed[static_cast<std::size_t>(s_.parts.parts[static_cast<std::size_t>(p)].slot)];
            const auto alts = wear_alternates(worn);
            const int next = p < 0 || p == worn || std::find(alts.begin(), alts.end(), p) != alts.end() ? -1 : p;
            if (next != s_.preview) { s_.preview = next; ++s_.revision; }
        }
    }
}

std::optional<AptValue> CreateSkaterScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object == "Audio") { if (method == "PlaySound" && !args.empty()) play_sound(args[0].to_string()); return AptValue{}; }
    if (object != "Game") return std::nullopt;
    if (method == "SwatchRenderer_SetColour" && args.size() >= 4) { // swatch_renderer.apt: (ImageIndex, red, green, blue), 0..1
        const auto byte = [&](std::size_t i) { return static_cast<std::uint32_t>(std::clamp(args[i].to_number(), 0.0, 1.0) * 255.0 + .5); };
        const std::uint32_t rgba = byte(1) << 24 | byte(2) << 16 | byte(3) << 8 | 0xFFu;
        if (const auto* t = solid_texture ? solid_texture(rgba) : nullptr) images_[AptScript::number_to_string(args[0].to_number())] = t;
        return AptValue{};
    }
    if (method == "SwatchRenderer_FreeIndex") { if (!args.empty()) images_.erase(AptScript::number_to_string(args[0].to_number())); return AptValue{}; }
    const auto arg = [&](std::size_t i) { return i < args.size() ? static_cast<int>(args[i].to_number()) : 0; };
    const int menu = top();
    auto& rec = menus_[static_cast<std::size_t>(menu)];
    const auto thumb = [&](std::size_t i) { // the part of a thumbnail, none for the remove entry
        const auto at = static_cast<std::size_t>(std::max(0, arg(i)));
        return menu == m_part_thumbs && at < parts_.size() && parts_[at] >= 0 ? &s_.parts.parts[static_cast<std::size_t>(parts_[at])] : nullptr;
    };
    if (method == "CAC_GetTitleText") {
        if (menu == m_part_thumbs) return AptValue::of(thumbs_title_);
        if (menu == m_wear_styles && current_part_ >= 0 && s_.parts.parts[static_cast<std::size_t>(current_part_)].slot == skate_board) return AptValue::of("ID_CUSTOM_EDITDECK");
        return AptValue::of(kMenus[menu].title);
    }
    if (method == "CAC_GetFilterText" || method == "CAC_GetReceiptBalance") return AptValue::of(method == "CAC_GetFilterText" ? "#" : "");
    if (method == "CAC_GetNumItems") {
        if (menu == m_part_thumbs) return AptValue::of(static_cast<int>(parts_.size()));
        if (stamp_menu(menu)) return AptValue::of(static_cast<int>(stamps_.size())); // 0x825A73D8: the 400-byte stamp list
        if (menu == m_brand_filters) return AptValue::of(static_cast<int>(s_.brands.size()));
        return AptValue::of(static_cast<int>(rec.options.size()));
    }
    if (method == "CAC_GetCurrentMenuIndex") return AptValue::of(rec.current);
    if (method == "CAC_GetCurrentMenuMinWindowIndex") return AptValue::of(rec.window);
    if (method == "CAC_UpdateMenuIndices") { rec.current = arg(0); rec.window = arg(1); return AptValue{}; }
    if (method == "CAC_GetItemText") return AptValue::of(item_text(arg(0)));
    if (method == "CAC_GetDescriptionText") return AptValue::of(description(arg(0)));
    if (method == "CAC_GetItemUnlockHALID") { // 0x825FF3E0: what gives it ("Sell 25,000 boards")
        const auto* part = thumb(0);
        const auto name = !part ? std::string() : s_.parts.text(*part, unlock).empty() ? s_.parts.text(*part, sponsor_unlock) : s_.parts.text(*part, unlock);
        return AptValue::of(name.empty() ? std::string("#") : halify("ID_" + name + "_UNLOCK"));
    }
    if (method == "CAC_GetInfoPanelType") { // 0x825A74F0
        if (banner_ == 1) return AptValue::of("petes");
        if (banner_ == 2) return AptValue::of("blurb");
        if (menu == m_part_thumbs) {
            const int i = arg(0);
            const int p = i >= 0 && static_cast<std::size_t>(i) < parts_.size() ? parts_[static_cast<std::size_t>(i)] : -1;
            return AptValue::of(p == kRemove ? std::string("blurb") : part_status(p));
        }
        return AptValue::of("noblurb");
    }
    if (method == "CAC_GetOptionType") return AptValue::of(option_type(arg(0)));
    if (method == "CAC_IsPartNew") return AptValue::of(thumb(0) && s_.is_new(*thumb(0))); // 0x825A7600
    if (method == "CAC_GetThumbnailFileName") return AptValue::of(thumbnail(arg(0)));
    if (method == "CAC_GetSponsorLogoFileName") { // 0x825FFA38: the brand's sponsor logo
        if (menu != m_part_thumbs) return AptValue::of("no_image");
        const int i = arg(0);
        const int p = i >= 0 && static_cast<std::size_t>(i) < parts_.size() ? parts_[static_cast<std::size_t>(i)] : -1;
        if (p < 0) return AptValue::of("no_image");
        auto brand = s_.parts.text(s_.parts.parts[static_cast<std::size_t>(p)], manufacturer_id);
        if (brand.empty()) brand = "no_brand";
        // sub_82604070: the first brand (leaf sponsor, by key) whose name equals the ManufacturerID
        const auto at = std::find_if(s_.brands.begin(), s_.brands.end(), [&](const Collection* c) { return s_.attrib.field(*c, "name") == brand; });
        const auto logo = at != s_.brands.end() ? s_.attrib.field(**at, "Hash_FF4850A86FD9E4C9") : std::string();
        return AptValue::of(logo.empty() ? std::string("no_image") : logo);
    }
    if (method == "CAC_GetIntegerValue") return AptValue::of(integer_value(arg(0)));
    if (method == "CAC_GetStringValue") return AptValue::of(string_value(arg(0)));
    if (method == "CAC_GetColours") { // 0x825A77D8: r, g, b per colour (the swatch)
        std::vector<AptValue> v;
        for (const auto& c : s_.colours_for_zone(colour_slot(option_at(menu, arg(0)))))
            for (int k = 0; k < 3; ++k) v.push_back(AptValue::of(static_cast<double>(c.swatch[static_cast<std::size_t>(k)])));
        return array(std::move(v));
    }
    if (method == "CAC_GetBannerType") return AptValue::of(banner_ == 0 ? "slappys" : banner_ == 1 ? "petes" : "none");
    if (method == "CAC_GetButtonHelpTextA") {
        const int a = kMenus[menu].a_text;
        const int o = option_at(menu, rec.current);
        if (a == 1) return AptValue::of(menu == m_main && (o == 47 || o == 48) ? "#" : "ID_COMMON_SELECT");
        return AptValue::of(a == 2 ? "ID_COMMON_ACCEPT" : "#");
    }
    if (method == "CAC_GetButtonHelpTextB") {
        static constexpr std::array<const char*, 4> k{"#", "ID_CAC_EXIT", "ID_COMMON_BACK", "ID_CAC_CHANGE_GRAPHIC"};
        return AptValue::of(k[static_cast<std::size_t>(std::clamp(kMenus[menu].b_type, 0, 3))]);
    }
    if (method == "OnMenuHilight") { // 0x825FEDB8
        const int i = arg(1);
        rec.current = i;
        if (menu == m_part_thumbs) {
            current_part_ = i >= 0 && static_cast<std::size_t>(i) < parts_.size() ? parts_[static_cast<std::size_t>(i)] : -1;
            preview_pending_ = true;
            preview_timer_ = 0.0;
        } else if (menu == m_style) {
            const int o = option_at(menu, i);
            if (o >= 49 && o <= 52) s_.gesture_request = gesture_slots_[static_cast<std::size_t>(o == 49 ? 0 : o == 50 ? 3 : o == 51 ? 2 : 1)];
        }
        return AptValue{};
    }
    if (method == "OnMenuSelect") { select(arg(1)); return AptValue{}; }
    if (method == "CAC_OnThumbnailSelect") { select_thumbnail(arg(0)); return AptValue{}; }
    if (method == "OnMenuGetItemEnabled") return AptValue::of(true);
    return std::nullopt;
}

} // namespace skate3::assets
