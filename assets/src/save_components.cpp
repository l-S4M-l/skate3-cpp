// SPDX-License-Identifier: GPL-3.0-only
// ==== saves ==== The profile components table and typed codecs (skate3/assets/save_components.hpp).
#include "skate3/assets/save_components.hpp"
#include <algorithm>
#include <bit>
#include <stdexcept>
#include <utility>

namespace skate3::assets {
namespace {
using S = SaveComponentInfo::Status;
constexpr std::string_view kContainer = "research/SAVE_PROFILE_AND_CONTAINER.md", kSkater = "research/SAVE_SKATER_TEAM_GRAPHICS.md",
                           kCareer = "research/SAVE_CAREER.md";
// Names follow the specs; "?" = not identified yet (the bytes are kept and written back unchanged).
constexpr std::array kComponents{
    SaveComponentInfo{0xA87DCAF2u, 0x2F201190u, 1, "IMemcardSavable::SaveMemcardSaveVersion (0x401 format marker)", kContainer, S::typed},
    SaveComponentInfo{0xA87DCAF2u, 0xDC90B828u, 1, "UnlockablesBackEnd::Data (unlocks)", "research/FREEPLAY_RETAIL_PARITY.md", S::hooked},
    SaveComponentInfo{0x00009946u, 0x631BF1BCu, 8, "CACBackEnd::Data (the five skaters, cached online graphics)", kSkater, S::hooked},
    SaveComponentInfo{0xE9F3BBB9u, 0xB769659Du, 13, "ProfileBackEnd::Settings (options)", kContainer, S::hooked},
    SaveComponentInfo{0xE9F3BBB9u, 0x900625F7u, 5, "ProfileBackEnd::ProfileData (profile name, flags)", kContainer, S::hooked},
    SaveComponentInfo{0xE9F3BBB9u, 0x942814DAu, 3, "ProfileBackEnd::MusicPlayer (music mode, playlist)", kContainer, S::hooked},
    SaveComponentInfo{0xE9F3BBB9u, 0xB3332152u, 2, "ProfileBackEnd::GodHandSettings", kContainer, S::typed},
    SaveComponentInfo{0xBDF5EEA4u, 0xBDF5EEA4u, 1, "online (flag word)", kContainer, S::typed},
    SaveComponentInfo{0xF20E404Au, 0x128302A4u, 21, "StatsBackEnd::Data (statistics, personal bests, Hall of Meat, tricks)", kSkater, S::typed},
    SaveComponentInfo{0x1CF68BAEu, 0x42159EA4u, 4, "DynamicObjectsBackEnd::Data (moved world objects)", kSkater, S::typed},
    SaveComponentInfo{0x34DD3DFDu, 0xAD4FAB48u, 3, "cChallengeDynamicHullManager::Data (challenge hull states)", kSkater, S::typed},
    SaveComponentInfo{0x34DD3DFDu, 0x5F4CAD58u, 1, "cChallengeDiscoveryManager (discovered challenges)", kSkater, S::typed},
    SaveComponentInfo{0x710A6B95u, 0x3EBBFCEBu, 0, "Observatory::ActionData (pending / fired progression actions)", kCareer, S::hooked},
    SaveComponentInfo{0x710A6B95u, 0xCF5EA754u, 3, "Observatory::ChallengeStatusData (challenges)", kCareer, S::hooked},
    SaveComponentInfo{0x710A6B95u, 0xCFA69F92u, 1, "Observatory::RewardData (board sales, cash)", kCareer, S::typed},
    SaveComponentInfo{0x710A6B95u, 0x51B2EBB6u, 1, "cObservatoryStategraphEvaluator::Data (Lua SharedVars)", kCareer, S::typed},
    SaveComponentInfo{0x710A6B95u, 0xA3BDD9CFu, 8, "Progression::TeamData (team name, logo, members, textures)", kCareer, S::hooked},
    SaveComponentInfo{0x710A6B95u, 0x8862C6F1u, 0, "Progression::TeamBrandManagerData (unlocked brand assets)", kCareer, S::typed},
    SaveComponentInfo{0x710A6B95u, 0x7D79549Fu, 0, "Progression::RewardTracker (pending reward popups)", kCareer, S::typed},
    SaveComponentInfo{0x710A6B95u, 0x039F1665u, 1, "Progression::PlayerTimeManager (play time)", kCareer, S::typed},
    SaveComponentInfo{0x710A6B95u, 0x40DD4CE8u, 2, "Progression::Data (current world location)", kCareer, S::typed},
};

// One visitor per direction, so each layout is written once (visit_*) and read and written by the same code.
struct Rd {
    TupleReader r;
    std::size_t n = 0;
    bool more() const { return r.remaining() > 0; }
    void u8(std::uint8_t& v) { if (more()) { v = r.u8(); ++n; } }
    void b(bool& v) { if (more()) { v = r.u8() != 0; ++n; } }
    void u32(std::uint32_t& v) { if (more()) { v = r.u32(); ++n; } }
    void i32(std::int32_t& v) { if (more()) { v = r.i32(); ++n; } }
    void u64(std::uint64_t& v) { if (more()) { v = r.u64(); ++n; } }
    void f32(float& v) { if (more()) { v = r.f32(); ++n; } }
    template <std::size_t N> void bytes(std::array<std::uint8_t, N>& v) {
        if (!more()) return;
        const auto t = r.bytes(N);
        std::copy(t.begin(), t.end(), v.begin());
        ++n;
    }
    void blob(std::vector<std::uint8_t>& v) { if (more()) { const auto t = r.any(); v.assign(t.begin(), t.end()); ++n; } }
    void sized_blob(std::vector<std::uint8_t>& v) { std::uint32_t size = 0; u32(size); blob(v); } // u32 size, then the bytes
    template <class T, class F> void list(std::vector<T>& v, F each) {
        if (!more()) return;
        std::uint32_t count = 0;
        u32(count);
        if (count > r.remaining()) throw std::runtime_error("save component: list of " + std::to_string(count) + " longer than the leaf");
        v.resize(count);
        for (auto& e : v) each(e);
    }
};
struct Wr {
    TupleWriter w;
    std::size_t limit = 0, n = 0;
    bool room() { return n < limit && (++n, true); }
    void u8(std::uint8_t v) { if (room()) w.u8(v); }
    void b(bool v) { if (room()) w.flag(v); }
    void u32(std::uint32_t v) { if (room()) w.u32(v); }
    void i32(std::int32_t v) { if (room()) w.i32(v); }
    void u64(std::uint64_t v) { if (room()) w.u64(v); }
    void f32(float v) { if (room()) w.f32(v); }
    template <std::size_t N> void bytes(const std::array<std::uint8_t, N>& v) { if (room()) w.bytes(v); }
    void blob(const std::vector<std::uint8_t>& v) { if (room()) w.bytes(v); }
    void sized_blob(const std::vector<std::uint8_t>& v) { u32(static_cast<std::uint32_t>(v.size())); blob(v); }
    template <class T, class F> void list(const std::vector<T>& v, F each) {
        if (n >= limit) return;
        u32(static_cast<std::uint32_t>(v.size()));
        const auto fields = std::exchange(limit, std::numeric_limits<std::size_t>::max()); // whole, also when it has grown since it was read
        for (const auto& e : v) each(e);
        limit = fields;
    }
};
template <class T, class F> T decode_with(const MemcardChunk& leaf, F visit) {
    T s;
    Rd rd{TupleReader(leaf)};
    visit(rd, s);
    s.tuples = rd.n;
    while (rd.more()) {
        const auto t = rd.r.any();
        s.extra.emplace_back(t.begin(), t.end());
    }
    return s;
}
template <class T, class F> void encode_with(const T& s, MemcardChunk& leaf, F visit) {
    Wr wr{{}, s.tuples};
    visit(wr, s);
    for (const auto& e : s.extra) wr.w.bytes(e);
    leaf.tuples = std::move(wr.w.tuples);
}

const auto visit_settings = [](auto& v, auto& s) { // SaveSettings 825004B0 tuple order (the OBJ offsets are not in order)
    v.f32(s.sfx_volume); v.f32(s.dialogue_volume); v.f32(s.music_volume); v.u64(s.sfx_pack); v.f32(s.video_calibration);
    v.b(s.subtitles); v.b(s.mini_map); v.b(s.trick_analyzer); v.u8(s.unknown160); v.b(s.manual_meter); v.b(s.hud);
    v.u8(s.unknown162); v.b(s.vibration); v.i32(s.units); v.u8(s.unknown172); v.i32(s.unknown176); v.i32(s.difficulty);
    v.i32(s.hom_mode); v.i32(s.camera_height); v.b(s.invert_y); v.b(s.invert_x); v.b(s.auto_sign_in); v.b(s.grind_transparency);
    v.b(s.feed_bootflow); v.b(s.feed_chyron); v.b(s.feed_incoming); v.b(s.feed_outgoing); v.b(s.cam_man); v.u8(s.unknown166);
    v.b(s.feed_status);
};
const auto visit_profile_data = [](auto& v, auto& s) {
    v.bytes(s.name.raw); v.bytes(s.nickname.raw);
    v.i32(s.new_profile); v.i32(s.flags); v.i32(s.one_shot); v.i32(s.popup_shown); v.u64(s.online_user_id);
};
const auto visit_music_player = [](auto& v, auto& s) {
    v.i32(s.song_index); v.i32(s.mode); v.bytes(s.playlist.raw);
    for (auto& id : s.songs) v.u32(id);
    v.i32(s.count);
};
const auto visit_god_hand = [](auto& v, auto& s) { v.bytes(s.raw); };
const auto visit_online = [](auto& v, auto& s) { v.i32(s.flags); };
const auto visit_stats = [](auto& v, auto& s) { // sub_8250F130 / 0x8250ED50
    v.list(s.statistics, [&](auto& e) { v.f32(e); });
    v.list(s.dmo, [&](auto& e) { v.f32(e); });
    v.list(s.personal_bests, [&](auto& e) { v.f32(e); });
    v.list(s.time_moving, [&](auto& e) { v.f32(e); });
    v.sized_blob(s.bail);
    v.u32(s.hom_count);
    v.u32(s.hom_size);
    for (auto& h : s.hom) v.blob(h);
    v.list(s.tricks, [&](auto& t) { v.u32(t[0]); v.u32(t[1]); v.u32(t[2]); });
};
const auto visit_dynamic_objects = [](auto& v, auto& s) { // 0x82510698 / 0x82510520
    v.list(s.locators, [&](auto& l) { v.bytes(l); });
    v.u32(s.tick);
};
const auto visit_challenge_hulls = [](auto& v, auto& s) { v.sized_blob(s.buffer); }; // 0x82D51F80
const auto visit_challenge_discovery = [](auto& v, auto& s) { // sub_8255C6A0 / sub_8255C580
    v.b(s.flag);
    v.list(s.entries, [&](auto& e) { v.u64(e.first); v.u32(e.second); });
};

const auto visit_observatory_actions = [](auto& v, auto& s) { for (auto& id : s.pending) v.u64(id); for (auto& id : s.fired) v.u64(id); };
const auto visit_reward_data = [](auto& v, auto& s) {
    v.u32(s.board_sales_first_completion); v.u32(s.board_sales_tier1_upgrade); v.u32(s.board_sales_bonus_and_royalty);
    v.u32(s.board_sales_online_profile); v.u32(s.cash); v.u32(s.lifetime_cash);
};
const auto visit_shared_vars = [](auto& v, auto& s) { v.sized_blob(s.table); };
const auto visit_team_data = [](auto& v, auto& s) {
    v.bytes(s.name);
    v.u64(s.logo);
    for (auto& m : s.members) { v.bytes(m.name); v.u8(m.active); }
    for (auto& t : s.slots) { v.u32(t.width); v.u32(t.height); v.u32(t.format); v.u32(t.mips); v.blob(t.bytes); }
};
const auto visit_team_brand = [](auto& v, auto& s) { v.bytes(s.bits); };
const auto visit_reward_tracker = [](auto& v, auto& s) { v.u32(s.consumed); v.u32(s.pending); for (auto& id : s.speeches) v.u64(id); };
const auto visit_player_time = [](auto& v, auto& s) { v.list(s.pairs, [&](auto& p) { v.u32(p.seconds); v.u32(p.entered); }); };
const auto visit_progression_location = [](auto& v, auto& s) { v.u64(s.district); v.bytes(s.name); };

// LuaBindUtil::SerializeTable 82D9FAF0 (SAVE_CAREER.md 3.6): an entry is a key then a value, each a header byte
// (lua type << 4 | 1 | 2 key | 4 compact | 8 true) and its payload; a table ends with a zero byte.
struct LuaTableReader {
    std::span<const std::uint8_t> t;
    std::size_t at = 0;
    std::uint8_t byte() {
        if (at >= t.size()) throw std::runtime_error("SharedVars table: truncated");
        return t[at++];
    }
    std::string identifier() { // PackIdentifier 82D9F980: 5-bit codes, LSB first; 28 = the next code is upper case; 0 ends
        std::string out;
        std::size_t bit = 0;
        const auto bits = [&](int n) {
            unsigned v = 0;
            for (int k = 0; k < n; ++k, ++bit) {
                const std::size_t i = at + bit / 8;
                if (i >= t.size()) throw std::runtime_error("SharedVars table: truncated identifier");
                v |= unsigned(t[i] >> (bit % 8) & 1) << k;
            }
            return v;
        };
        for (;;) {
            const unsigned code = bits(5);
            if (code == 0) break;
            if (code <= 26) out += static_cast<char>('a' + code - 1);
            else if (code == 27) out += '_';
            else if (const unsigned upper = code == 28 ? bits(5) : 0; upper >= 1 && upper <= 26) out += static_cast<char>('A' + upper - 1);
            else throw std::runtime_error("SharedVars table: bad identifier code");
        }
        at += (bit + 7) / 8;
        return out;
    }
    std::string text() { std::string out; for (char c; (c = static_cast<char>(byte())) != 0;) out += c; return out; }
    // a value or key after its header byte h; returns the string form of a string key ("" otherwise)
    // `depth` bounds nested tables: each level costs one byte of input, so a corrupt blob could otherwise recurse until
    // the stack overflows (TU3's SharedVars tables nest a few levels).
    std::string payload(std::uint8_t h, int depth = 0) {
        const bool compact = h & 4;
        switch (h >> 4) {
        case 1: return {};
        case 2: at += 4; return {};
        case 3: at += compact ? 1 : 4; return {};
        case 4: return compact ? identifier() : text();
        case 5:
            if (depth >= 256) throw std::runtime_error("SharedVars table: nested too deeply");
            while (const auto inner = byte()) { payload(inner, depth + 1); payload(byte(), depth + 1); }
            return {};
        case 6: { std::uint32_t n = 0; for (int k = 0; k < 4; ++k) n = n << 8 | byte(); at += n; return {}; }
        case 7: { const auto n = byte(); at += n + 4u; return {}; }
        default: throw std::runtime_error("SharedVars table: unknown value type");
        }
    }
    struct Entry { std::string key; std::size_t value_header = 0; std::uint8_t value = 0; };
    std::vector<Entry> top() {
        std::vector<Entry> out;
        while (at < t.size()) {
            const auto kh = byte();
            if (kh == 0) break;
            Entry e;
            e.key = (kh >> 4) == 4 ? payload(kh) : (payload(kh), std::string());
            e.value_header = at;
            e.value = byte();
            payload(e.value);
            out.push_back(std::move(e));
        }
        if (at > t.size()) throw std::runtime_error("SharedVars table: truncated");
        return out;
    }
};

std::uint32_t be32(std::span<const std::uint8_t> b, std::size_t at) {
    return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | b[at + 3];
}
void put32(std::span<std::uint8_t> b, std::size_t at, std::uint32_t v) {
    for (int k = 0; k < 4; ++k) b[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(v >> (24 - 8 * k));
}
std::uint64_t be64(std::span<const std::uint8_t> b, std::size_t at) { return std::uint64_t(be32(b, at)) << 32 | be32(b, at + 4); }
void put64(std::span<std::uint8_t> b, std::size_t at, std::uint64_t v) {
    put32(b, at, static_cast<std::uint32_t>(v >> 32));
    put32(b, at + 4, static_cast<std::uint32_t>(v));
}
} // namespace

std::span<const SaveComponentInfo> save_component_table() { return kComponents; }
const SaveComponentInfo* save_component_info(std::uint32_t tag) {
    for (const auto& c : kComponents)
        if (c.tag == tag) return &c;
    return nullptr;
}

std::string SaveName32::text() const {
    const auto end = std::find(raw.begin(), raw.end(), std::uint8_t{0});
    return {raw.begin(), end};
}
void SaveName32::set(std::string_view s) {
    if (text() == s) return;
    raw.fill(0);
    std::copy_n(s.begin(), std::min<std::size_t>(s.size(), 31), raw.begin());
}

SaveDynamicLocator read_dynamic_locator(const std::array<std::uint8_t, 112>& raw) {
    SaveDynamicLocator l;
    const auto f = [&](std::size_t at) { return std::bit_cast<float>(be32(raw, at)); };
    for (std::size_t k = 0; k < 4; ++k) {
        l.rotation[k] = f(4 * k);
        l.position[k] = f(16 + 4 * k);
        l.initial_rotation[k] = f(32 + 4 * k);
        l.initial_position[k] = f(48 + 4 * k);
    }
    l.locator_id = be64(raw, 64);
    l.model_id = be64(raw, 72);
    l.attachment_time = static_cast<std::int32_t>(be32(raw, 80));
    l.priority = static_cast<std::int32_t>(be32(raw, 96));
    l.safety = static_cast<std::int32_t>(be32(raw, 100));
    return l;
}
void write_dynamic_locator(const SaveDynamicLocator& l, std::array<std::uint8_t, 112>& raw) {
    const auto f = [&](std::size_t at, float v) { put32(raw, at, std::bit_cast<std::uint32_t>(v)); };
    for (std::size_t k = 0; k < 4; ++k) {
        f(4 * k, l.rotation[k]);
        f(16 + 4 * k, l.position[k]);
        f(32 + 4 * k, l.initial_rotation[k]);
        f(48 + 4 * k, l.initial_position[k]);
    }
    put64(raw, 64, l.locator_id);
    put64(raw, 72, l.model_id);
    put32(raw, 80, static_cast<std::uint32_t>(l.attachment_time));
    put32(raw, 96, static_cast<std::uint32_t>(l.priority));
    put32(raw, 100, static_cast<std::uint32_t>(l.safety));
}

std::vector<SaveChallengeHulls::State> SaveChallengeHulls::states() const { // UnpackHullStates 0x82D52238
    std::vector<State> out;
    if (buffer.size() < 12) return out;
    const std::size_t n = std::min<std::size_t>(be32(buffer, 8), (buffer.size() - 12) / 12);
    for (std::size_t i = 0; i < n; ++i) out.push_back({be64(buffer, 12 + 12 * i), be32(buffer, 20 + 12 * i)});
    return out;
}
void SaveChallengeHulls::set_states(std::vector<State> s) { // PackHullStates 0x82D52138
    buffer.resize(std::max<std::size_t>(buffer.size(), 3096), std::uint8_t{0});
    std::sort(s.begin(), s.end(), [](const State& a, const State& b) { return a.hull < b.hull; });
    if (s.size() > 256) s.resize(256);
    if (be32(buffer, 0) == 0) put32(buffer, 0, 3);
    put32(buffer, 8, static_cast<std::uint32_t>(s.size()));
    for (std::size_t i = 0; i < 256; ++i) {
        put64(buffer, 12 + 12 * i, i < s.size() ? s[i].hull : ~std::uint64_t(0));
        put32(buffer, 20 + 12 * i, i < s.size() ? s[i].state : 0xFFFFFFFFu);
    }
}

std::optional<bool> SaveSharedVars::flag(std::string_view name) const {
    for (const auto& [key, value] : flags())
        if (key == name) return value;
    return std::nullopt;
}
std::vector<std::pair<std::string, bool>> SaveSharedVars::flags() const {
    std::vector<std::pair<std::string, bool>> out;
    for (const auto& e : LuaTableReader{table}.top())
        if (!e.key.empty() && (e.value >> 4) == 1) out.emplace_back(e.key, (e.value & 8) != 0);
    return out;
}
void SaveSharedVars::set_flag(std::string_view name, bool value) {
    for (const auto& e : LuaTableReader{table}.top())
        if (e.key == name && (e.value >> 4) == 1) {
            table[e.value_header] = static_cast<std::uint8_t>(value ? e.value | 8 : e.value & ~8);
            return;
        }
    if (table.empty()) table.push_back(0);
    std::vector<std::uint8_t> entry{0x43}; // a raw string key (the loader reads raw and compact keys alike)
    entry.insert(entry.end(), name.begin(), name.end());
    entry.push_back(0);
    entry.push_back(value ? 0x19 : 0x11);
    table.insert(table.end() - 1, entry.begin(), entry.end());
}
std::string SaveTeamData::text(const std::array<std::uint8_t, 17>& raw) {
    const auto end = std::find(raw.begin(), raw.end(), std::uint8_t{0});
    return {raw.begin(), end};
}
void SaveTeamData::set_text(std::array<std::uint8_t, 17>& raw, std::string_view s) {
    if (text(raw) == s) return;
    raw.fill(0);
    std::copy_n(s.begin(), std::min<std::size_t>(s.size(), 16), raw.begin());
}
std::string SaveProgressionLocation::text() const {
    const auto end = std::find(name.begin(), name.end(), std::uint8_t{0});
    return {name.begin(), end};
}

SaveSettings decode_save_settings(const MemcardChunk& l) { return decode_with<SaveSettings>(l, visit_settings); }
void encode_save_settings(const SaveSettings& s, MemcardChunk& l) { encode_with(s, l, visit_settings); }
SaveProfileData decode_save_profile_data(const MemcardChunk& l) { return decode_with<SaveProfileData>(l, visit_profile_data); }
void encode_save_profile_data(const SaveProfileData& s, MemcardChunk& l) { encode_with(s, l, visit_profile_data); }
SaveMusicPlayer decode_save_music_player(const MemcardChunk& l) { return decode_with<SaveMusicPlayer>(l, visit_music_player); }
void encode_save_music_player(const SaveMusicPlayer& s, MemcardChunk& l) { encode_with(s, l, visit_music_player); }
SaveGodHand decode_save_god_hand(const MemcardChunk& l) { return decode_with<SaveGodHand>(l, visit_god_hand); }
void encode_save_god_hand(const SaveGodHand& s, MemcardChunk& l) { encode_with(s, l, visit_god_hand); }
SaveOnline decode_save_online(const MemcardChunk& l) { return decode_with<SaveOnline>(l, visit_online); }
void encode_save_online(const SaveOnline& s, MemcardChunk& l) { encode_with(s, l, visit_online); }
SaveStats decode_save_stats(const MemcardChunk& l) { return decode_with<SaveStats>(l, visit_stats); }
void encode_save_stats(const SaveStats& s, MemcardChunk& l) { encode_with(s, l, visit_stats); }
SaveDynamicObjects decode_save_dynamic_objects(const MemcardChunk& l) { return decode_with<SaveDynamicObjects>(l, visit_dynamic_objects); }
void encode_save_dynamic_objects(const SaveDynamicObjects& s, MemcardChunk& l) { encode_with(s, l, visit_dynamic_objects); }
SaveChallengeHulls decode_save_challenge_hulls(const MemcardChunk& l) { return decode_with<SaveChallengeHulls>(l, visit_challenge_hulls); }
void encode_save_challenge_hulls(const SaveChallengeHulls& s, MemcardChunk& l) { encode_with(s, l, visit_challenge_hulls); }
SaveChallengeDiscovery decode_save_challenge_discovery(const MemcardChunk& l) { return decode_with<SaveChallengeDiscovery>(l, visit_challenge_discovery); }
void encode_save_challenge_discovery(const SaveChallengeDiscovery& s, MemcardChunk& l) { encode_with(s, l, visit_challenge_discovery); }
SaveObservatoryActions decode_save_observatory_actions(const MemcardChunk& l) { return decode_with<SaveObservatoryActions>(l, visit_observatory_actions); }
void encode_save_observatory_actions(const SaveObservatoryActions& s, MemcardChunk& l) { encode_with(s, l, visit_observatory_actions); }
SaveRewardData decode_save_reward_data(const MemcardChunk& l) { return decode_with<SaveRewardData>(l, visit_reward_data); }
void encode_save_reward_data(const SaveRewardData& s, MemcardChunk& l) { encode_with(s, l, visit_reward_data); }
SaveSharedVars decode_save_shared_vars(const MemcardChunk& l) { return decode_with<SaveSharedVars>(l, visit_shared_vars); }
void encode_save_shared_vars(const SaveSharedVars& s, MemcardChunk& l) { encode_with(s, l, visit_shared_vars); }
SaveTeamData decode_save_team_data(const MemcardChunk& l) { return decode_with<SaveTeamData>(l, visit_team_data); }
void encode_save_team_data(const SaveTeamData& s, MemcardChunk& l) { encode_with(s, l, visit_team_data); }
SaveTeamBrand decode_save_team_brand(const MemcardChunk& l) { return decode_with<SaveTeamBrand>(l, visit_team_brand); }
void encode_save_team_brand(const SaveTeamBrand& s, MemcardChunk& l) { encode_with(s, l, visit_team_brand); }
SaveRewardTracker decode_save_reward_tracker(const MemcardChunk& l) { return decode_with<SaveRewardTracker>(l, visit_reward_tracker); }
void encode_save_reward_tracker(const SaveRewardTracker& s, MemcardChunk& l) { encode_with(s, l, visit_reward_tracker); }
SavePlayerTime decode_save_player_time(const MemcardChunk& l) { return decode_with<SavePlayerTime>(l, visit_player_time); }
void encode_save_player_time(const SavePlayerTime& s, MemcardChunk& l) { encode_with(s, l, visit_player_time); }
SaveProgressionLocation decode_save_progression_location(const MemcardChunk& l) { return decode_with<SaveProgressionLocation>(l, visit_progression_location); }
void encode_save_progression_location(const SaveProgressionLocation& s, MemcardChunk& l) { encode_with(s, l, visit_progression_location); }

} // namespace skate3::assets
