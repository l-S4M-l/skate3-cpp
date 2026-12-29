// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/assets/stats_backend.hpp"
#include "skate3/assets/fe_format.hpp"
#include "skate3/assets/hud_party.hpp"
#include "skate3/assets/profile_save.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <stdexcept>
#include <random>
#include <limits>

namespace skate3::assets {
namespace {
std::vector<std::uint8_t> empty_hom_record() {
    // SaveData 8250F31C creates a temporary BailScoringOutData (82DACBF8)
    // and calls HOMResultsData::Reset (825108F0) for each unused record.
    std::vector<std::uint8_t> record(0x580);
    const auto put_word = [&](std::size_t offset, std::uint32_t value) {
        for (unsigned byte = 0; byte < 4; ++byte)
            record[offset + byte] = static_cast<std::uint8_t>(value >> (24 - byte * 8));
    };
    for (std::size_t bone = 0; bone < 25; ++bone) {
        put_word(0x20 * bone + 0x10, 0xffffffffu);
        put_word(0x20 * bone + 0x14, 0xffffffffu);
    }
    for (std::size_t set = 0; set < 3; ++set)
        for (std::size_t entity = 0; entity < 8; ++entity)
            put_word(0x320 + 0x6c * set + 0xc * entity + 4, 0xffffffffu);
    put_word(0x510, 0xffffffffu);
    const auto now = std::time(nullptr);
    std::tm date{};
#ifdef _WIN32
    const bool have_time = localtime_s(&date, &now) == 0;
#else
    const bool have_time = localtime_r(&now, &date) != nullptr;
#endif
    if (have_time) {
        const std::array parts{date.tm_year + 1900, date.tm_mon + 1, date.tm_mday, date.tm_hour, date.tm_min, date.tm_sec};
        for (std::size_t i = 0; i < parts.size(); ++i) put_word(0x520 + 4 * i, static_cast<std::uint32_t>(parts[i]));
    }
    return record;
}
}
StatsDefinitions StatsDefinitions::from_tu3(std::span<const std::uint8_t> bytes, std::uint32_t base) {
    auto offset = [&](std::uint32_t address, std::size_t size) {
        if(address < base || std::uint64_t(address-base)+size>bytes.size()) throw std::runtime_error("Stats: truncated TU3 image");
        return std::size_t(address-base);
    };
    auto word = [&](std::uint32_t a) { const auto o=offset(a,4); return std::uint32_t(bytes[o])<<24|std::uint32_t(bytes[o+1])<<16|std::uint32_t(bytes[o+2])<<8|bytes[o+3]; };
    auto str = [&](std::uint32_t a) { std::string s; auto o=offset(a,1); for(;o<bytes.size()&&bytes[o]&&s.size()<128;++o)s+=char(bytes[o]);
        if(o==bytes.size()||s.size()==128)throw std::runtime_error("Stats: unterminated TU3 string"); return s; };
    auto title = [&](std::uint32_t a) { auto name = str(a); if (!name.starts_with("ID_")) throw std::runtime_error("Stats: incompatible TU3 title table"); return name; };
    StatsDefinitions out;
    using F=StatDefinition::Format;
    for(unsigned i=0;i<65;++i){const auto a=0x83043AE8u+12*i;StatDefinition d;
        d.visible=bytes[offset(a,1)]!=0;d.title=title(word(a+4));d.initial=std::bit_cast<float>(word(a+8));
        // Native GetStatsValue's switch table: preserve its per-index formatting.
        switch(word(0x8250D71Cu+4*i)){
        case 0x8250D9E0:d.format=F::time;break;
        case 0x8250DB0C:d.format=F::objects;break;
        case 0x8250DB30:d.format=F::time;break;
        case 0x8250D954:d.format=F::distance_integer;break;
        case 0x8250D8FC:d.format=F::distance;break;
        case 0x8250D820:d.format=F::percent;break;
        case 0x8250DC9C:d.format=F::collision;break;
        case 0x8250DC6C:d.format=F::currency;break;
        case 0x8250D8BC:d.format=F::boards;break;
        case 0x8250DFA4:break;
        default:throw std::runtime_error("Stats: incompatible TU3 formatting dispatch");}
        out.statistics.push_back(std::move(d));
    }
    // GetPersonalBestsValue 8250E880..E91C builds this format array in its stack.
    // Read the immediate stores from the executable instead of shipping the table.
    std::array<int,32> regs{};std::array<int,35> formats{};std::array<bool,35> found{};
    for(auto a=0x8250E880u;a<0x8250E920u;a+=4){const auto w=word(a);const auto op=w>>26,rt=(w>>21)&31,ra=(w>>16)&31;const auto imm=static_cast<std::int16_t>(w);
        if(op==14&&ra==0)regs[rt]=imm;
        if(op==36&&ra==1&&imm>=0x80&&imm<=0x108&&(imm-0x80)%4==0){const auto i=(imm-0x80)/4;formats[i]=regs[rt];found[i]=true;}}
    for(unsigned i=0;i<35;++i){if(!found[i])throw std::runtime_error("Stats: missing TU3 personal-best format");const auto a=0x830438B8u+16*i;StatDefinition d;
        d.title=title(word(a+8));d.initial=d.threshold=std::bit_cast<float>(word(a+4));
        d.format=formats[i]==1?F::time:formats[i]==2?F::distance:formats[i]==3?F::currency:F::number;out.bests.push_back(std::move(d));}
    out.distance_cutoff = std::bit_cast<float>(word(0x82099920));
    out.object_movement_cutoff = std::bit_cast<float>(word(0x8209BE90));
    out.movement_tick_seconds = std::bit_cast<float>(word(0x820849C8));
    out.bail_damage = {std::bit_cast<float>(word(0x820641A8)), std::bit_cast<float>(word(0x82060C50)),
                       std::bit_cast<float>(word(0x8208824C))};
    for (unsigned i = 0; i < 332; ++i) out.trick_names.push_back(str(word(0x820862BCu + 24*i)));
    return out;
}
void StatsBackend::configure(StatsDefinitions d){
    if(d.statistics.size()!=65||d.bests.size()!=35)throw std::runtime_error("Stats: incomplete definitions");
    definitions_=std::move(d);configured_=true;
}
void StatsBackend::load(const ProfileSave& profile){
    data_={};fractions_={};dirty_=false;writable_=true;problem_.clear();
    const auto* leaf=profile.leaf(save_tag::stats_group,kSaveStatsTag);
    if(leaf){try{if(leaf->version!=21)throw std::runtime_error("unsupported StatsBackEnd version "+std::to_string(leaf->version));data_=decode_save_stats(*leaf);
        const auto expected = 19 + data_.statistics.size() + data_.dmo.size() + data_.personal_bests.size()
            + data_.time_moving.size() + 3 * data_.tricks.size();
        if (data_.tuples != expected) throw std::runtime_error("incomplete StatsBackEnd tuple stream");}
        catch(const std::exception& e){writable_=false;problem_=e.what();return;}}
    // Short arrays are legal in TU3's counted loader. Keep unknown longer arrays,
    // opaque HoM records, suffix tuples, and all other components untouched.
    if (configured_) {
        const auto before = data_.statistics.size() + data_.personal_bests.size();
        while (data_.statistics.size() < definitions_.statistics.size())
            data_.statistics.push_back(definitions_.statistics[data_.statistics.size()].initial);
        while (data_.personal_bests.size() < definitions_.bests.size())
            data_.personal_bests.push_back(definitions_.bests[data_.personal_bests.size()].initial);
        if (leaf) data_.tuples += data_.statistics.size() + data_.personal_bests.size() - before;
    }
    if(!leaf){data_.dmo.resize(13);data_.time_moving.resize(52);data_.bail.resize(44);data_.tricks.resize(332);
        const auto empty = empty_hom_record();
        for (auto& h : data_.hom) h = empty;
    }
}
bool StatsBackend::collect(ProfileSave& p){if(!available()||!dirty_)return false;
    auto& leaf=p.ensure_component(save_tag::stats_group,kSaveStatsTag,21);encode_save_stats(data_,leaf);p.mark_dirty();dirty_=false;return true;}
float StatsBackend::value(Statistic id)const{const auto i=unsigned(id);return i<data_.statistics.size()?data_.statistics[i]:0;}
float StatsBackend::best(PersonalBest id)const{const auto i=unsigned(id);return i<data_.personal_bests.size()?data_.personal_bests[i]:0;}
void StatsBackend::set(Statistic id,float v){const auto i=unsigned(id);if(!available()||i>=data_.statistics.size()||!std::isfinite(v))return;
    if(data_.statistics[i]!=v){data_.statistics[i]=v;dirty_=true;}}
void StatsBackend::add(Statistic id,float v){if(std::isfinite(v))set(id,value(id)+v);}
void StatsBackend::raise(PersonalBest id,float v){const auto i=unsigned(id);if(!available()||i>=definitions_.bests.size()||i>=data_.personal_bests.size()||!std::isfinite(v))return;
    if(v>data_.personal_bests[i]&&v>definitions_.bests[i].threshold){data_.personal_bests[i]=v;dirty_=true;}}
void StatsBackend::bank(Statistic id,float amount){const auto i=unsigned(id);if(!available()||i>=fractions_.size()||!std::isfinite(amount)||amount<0)return;
    fractions_[i]+=amount;const auto whole=std::trunc(fractions_[i]);if(whole>0){add(id,whole);fractions_[i]-=whole;}}
void StatsBackend::reset_transient(){fractions_={};}
void StatsBackend::trick(std::string_view name, bool landed) {
    if (!available()) return;
    const auto found = std::find(definitions_.trick_names.begin(), definitions_.trick_names.end(), name);
    if (found == definitions_.trick_names.end()) return;
    const auto i = static_cast<std::size_t>(found - definitions_.trick_names.begin());
    if (i >= data_.tricks.size()) return;
    auto& counters = data_.tricks[i];
    ++counters[0];
    ++counters[landed ? 1 : 2];
    dirty_ = true;
}
void StatsBackend::move_object(std::optional<unsigned> type, float displacement_squared) {
    // 827739C0..82773AD0: the same grabbed DMO and squared displacement
    // greater than 0.0001. Update DMO[0] and the per-type timer if known.
    if (!available() || !std::isfinite(displacement_squared) || displacement_squared <= definitions_.object_movement_cutoff) return;
    constexpr std::size_t type_count = 52;
    if (data_.dmo.empty()) {
        data_.dmo.resize(13);
        if (data_.tuples != std::numeric_limits<std::size_t>::max()) data_.tuples += data_.dmo.size();
    }
    data_.dmo[0] += definitions_.movement_tick_seconds;
    if (type && *type < type_count) {
        const auto before = data_.time_moving.size();
        if (before < type_count) data_.time_moving.resize(type_count);
        if (data_.tuples != std::numeric_limits<std::size_t>::max()) data_.tuples += data_.time_moving.size() - before;
        data_.time_moving[*type] += definitions_.movement_tick_seconds;
    }
    dirty_ = true;
}

void StatsBackend::finish_bail(const BailDamageResult& damage, float moving_seconds, float overall_seconds) {
    if (!available() || !std::isfinite(moving_seconds) || !std::isfinite(overall_seconds) || overall_seconds <= 0.f) return;

    std::array<std::uint32_t, 5> counts{}; // breaks, dislocations, sprains, bruises, scrapes
    for (const auto level : damage.levels) {
        if (level == BailDamageLevel::none) continue;
        const auto index = std::min(4, static_cast<int>(level));
        ++counts[4 - index];
    }

    // StatsBackEnd::UpdateBailStats 825100B0 writes these aggregate words
    // in the original 44-byte tuple. Keep unknown lengths opaque.
    if (data_.bail.size() == 44) {
        const auto read = [&](std::size_t offset) {
            const auto* p = data_.bail.data() + offset;
            return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
        };
        const auto write = [&](std::size_t offset, std::uint32_t value) {
            for (unsigned i = 0; i < 4; ++i) data_.bail[offset + i] = static_cast<std::uint8_t>(value >> (24 - 8 * i));
        };
        for (std::size_t i = 0; i < counts.size(); ++i) write(4 * i, read(4 * i) + counts[i]);
        write(36, std::bit_cast<std::uint32_t>(std::bit_cast<float>(read(36)) + overall_seconds));
        write(40, read(40) + 1);
        dirty_ = true;
    }

    // The offline record-statistics branch at 8250F820 uses last-frame
    // injury levels and counts any neck/head or groin injury once per bail.
    const std::array ids{Statistic::bones_broken, Statistic::dislocations, Statistic::sprains,
                         Statistic::bruises, Statistic::scrapes};
    for (std::size_t i = 0; i < counts.size(); ++i) add(ids[i], static_cast<float>(counts[i]));
    if (damage.levels[0] != BailDamageLevel::none || damage.levels[23] != BailDamageLevel::none) add(Statistic::head_hits, 1.f);
    if (damage.levels[24] != BailDamageLevel::none) add(Statistic::groin_hits, 1.f);
    add(Statistic::bail_time, moving_seconds);
    raise(PersonalBest::bones, static_cast<float>(counts[0]));
    raise(PersonalBest::bail_time, moving_seconds);
}

std::string StatsBackend::format(bool pb,unsigned i,int units)const{
    const auto& defs=pb?definitions_.bests:definitions_.statistics;const auto& values=pb?data_.personal_bests:data_.statistics;
    if(i>=defs.size()||i>=values.size())return {};
    float v=values[i];if(!std::isfinite(v))return "--";
    if(pb&&v<defs[i].threshold)return "--";
    using F=StatDefinition::Format;auto f=defs[i].format;
    if(!pb&&i==0&&!data_.dmo.empty())v=data_.dmo[0];
    if (f == F::objects) {
        const auto types = std::span(data_.time_moving).first(std::min<std::size_t>(data_.time_moving.size(), 52));
        v = static_cast<float>(std::ranges::count_if(types, [&](float seconds) { return seconds >= definitions_.object_movement_cutoff; }));
    }
    if(f==F::time)return v>0?HudHomScoringScreen::time_text(v)+" s":"0.0 s"; // 8250D9E0
    if(f==F::distance||f==F::distance_integer)return fe_distance(f==F::distance?v:std::trunc(v),units);
    if(f==F::percent){const auto total=value(Statistic::body_flip_success),success=value(Statistic::body_flips);return fe_number(total>0?std::clamp(std::trunc(success/total*100.f),0.f,100.f):0.f)+"%";}
    if(f==F::collision)return {}; // resolved by the frontend's retail collision label table
    if(f==F::currency)return "$"+fe_number(v,2); // FormatCurrency 8290DCB8, ID_COMMON_CURRENCY_FORMAT "$XXX,XXX.XX"
    return fe_number(std::trunc(v));
}
StatsRows StatsBackend::rows(bool pb,int units)const{StatsRows out;if(!available())return out;const auto& defs=pb?definitions_.bests:definitions_.statistics;
    for(unsigned i=0;i<defs.size();++i)if(pb||defs[i].visible)out.emplace_back(defs[i].title,format(pb,i,units));return out;}

StatsRows StatsBackend::loading_rows(unsigned count, int units, std::uint32_t seed) const {
    StatsRows rows;
    if (!available()) return rows;
    // 82607840 admits visible stats with a nonzero raw value. It shuffles and
    // caches up to 16, then 826060F0 shuffles that cache for the movie's request.
    std::vector<unsigned> eligible;
    for (unsigned i = 0; i < definitions_.statistics.size(); ++i)
        if (definitions_.statistics[i].visible && data_.statistics[i] != 0.f) eligible.push_back(i);
    // Host RNG. The native RNG seeding and shuffle are still unverified.
    std::mt19937 random(seed);
    std::shuffle(eligible.begin(), eligible.end(), random);
    eligible.resize(std::min<std::size_t>(eligible.size(), 16));
    std::shuffle(eligible.begin(), eligible.end(), random);
    for (const auto i : eligible) {
        if (rows.size() == count) break;
        rows.emplace_back(definitions_.statistics[i].title, format(false, i, units));
    }
    return rows;
}
}
