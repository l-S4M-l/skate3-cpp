// SPDX-License-Identifier: GPL-3.0-only
// build_retail_catalog: the challenge catalogue from the retail files at run time (retail_catalog.hpp).
//
// Layout of this file:
//   1. the row model: every collection of every vault in the order tools/mission_data/export.py lists them, the reference
//      resolution policy of its derive() (same vault, then the main banks) and Attrib value decoding;
//   2. spatial data: trigger volumes (0x00EB0019), locations (0x00EB0009) and splines (0x00EB0021) of the mission groups and
//      world streams, the global locators, the English strings;
//   3. the challenges (prepare_district.py:121-473);
//   4. the Challenge Map: locations, filters, districts (prepare_district.py:474-503, 644-688);
//   5. the career operations (prepare_district.py:505-640), followed from the progression graphs' Lua bytecode
//      (retail_catalog_lua.cpp).
// Evidence labels: RECOVERED = read from the retail data / TU3; where a rule is the packer's policy the Python line is cited.
#include "skate3/challenge/retail_catalog.hpp"
#include "retail_catalog_lua.hpp"
#include "skate3/assets/apt_localization.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/fe_format.hpp"
#include "skate3/assets/hud_party.hpp"
#include "skate3/assets/native_unlock_save.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/world_district.hpp"
#include "skate3/io/long_path.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace skate3::challenge {
namespace {
using assets::AttribCollection;
using assets::AttribDatabase;
using assets::AttribValue;
using assets::attrib_hash64;
using Bytes = std::span<const std::uint8_t>;
using Matrix = std::array<double, 16>; // row major, as stored (x, y, z axes and position, each with its w)

// ---------------------------------------------------------------- small helpers

std::string lower(std::string_view text) {
    std::string out(text);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
std::string hex16(std::uint64_t v, bool upper = true) {
    char buf[20];
    std::snprintf(buf, sizeof buf, upper ? "%016llX" : "%016llx", static_cast<unsigned long long>(v));
    return buf;
}
std::string file_name(std::string_view path) {
    const auto slash = path.find_last_of('/');
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}
std::string dir_name(std::string_view path) {
    const auto slash = path.find_last_of('/');
    return std::string(slash == std::string_view::npos ? std::string_view() : path.substr(0, slash));
}
std::vector<std::string_view> split(std::string_view text, char separator) {
    std::vector<std::string_view> out;
    for (;;) {
        const auto at = text.find(separator);
        out.push_back(text.substr(0, at));
        if (at == std::string_view::npos) break;
        text.remove_prefix(at + 1);
    }
    return out;
}
std::uint32_t be32(Bytes b, std::size_t at) {
    if (at > b.size() || b.size() - at < 4) throw std::runtime_error("read past the record");
    return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | std::uint32_t(b[at + 3]);
}
std::uint64_t be64(Bytes b, std::size_t at) { return std::uint64_t(be32(b, at)) << 32 | be32(b, at + 4); }
float bef(Bytes b, std::size_t at) { return std::bit_cast<float>(be32(b, at)); }
// A NUL-terminated string of a vault's string pool (export.py Catalog.string: "" for a null pointer).
std::string heap_string(Bytes heap, std::uint32_t pointer) {
    if (!pointer || pointer >= heap.size()) return {};
    const auto* begin = reinterpret_cast<const char*>(heap.data()) + pointer;
    const auto* end = reinterpret_cast<const char*>(heap.data()) + heap.size();
    return std::string(begin, std::find(begin, end, '\0'));
}
std::string utf8(const std::u16string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        std::uint32_t c = s[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (s[++i] - 0xDC00);
        else if (c >= 0xD800 && c < 0xE000) c = 0xFFFD; // a lone surrogate (Python decodes with errors='replace')
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += static_cast<char>(0xE0 | (c >> 12)); out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
        else { out += static_cast<char>(0xF0 | (c >> 18)); out += static_cast<char>(0x80 | ((c >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
    }
    return out;
}
std::string latin1_to_utf8(std::string_view s) {
    std::string out;
    for (const unsigned char c : s) {
        if (c < 0x80) out += static_cast<char>(c);
        else { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
    }
    return out;
}
std::string trim(std::string_view s) { // Python str.strip()
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return std::string(s);
}
double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
// Runs job(i) for i in [0, count) on `workers` threads; exceptions are the job's to catch.
template <class Job> void parallel_for(std::size_t count, unsigned workers, const Job& job) {
    if (count == 0) return;
    workers = static_cast<unsigned>((std::min)(std::size_t{(std::max)(workers, 1u)}, count));
    if (workers <= 1) {
        for (std::size_t i = 0; i < count; ++i) job(i);
        return;
    }
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> threads;
    for (unsigned t = 0; t < workers; ++t)
        threads.emplace_back([&] {
            for (;;) {
                const auto i = next.fetch_add(1);
                if (i >= count) return;
                job(i);
            }
        });
    for (auto& t : threads) t.join();
}

// ---------------------------------------------------------------- attrib keys

// Field / class / type keys. Names are RECOVERED strings (attrib_hash64 of the name is the key); the others are keys whose name
// is not known (roles RECOVERED from the data and TU3 as cited in prepare_district.py and research/CAREER_CHAIN.md).
struct Keys {
    std::uint64_t c_challenges = attrib_hash64("challenges"), c_global = attrib_hash64("challenge_global_data"),
                  c_local = attrib_hash64("challenge_local_data"), c_objective = attrib_hash64("challenge_objective"),
                  c_group = attrib_hash64("challenge_objectives_group"), c_failure = attrib_hash64("challenge_failure_objective"),
                  c_world = attrib_hash64("world"), c_fe_locations = attrib_hash64("fe_locations"), c_map_listing = attrib_hash64("map_listing"),
                  c_map_filter = attrib_hash64("map_filter"), c_map_category = attrib_hash64("map_category"),
                  c_map_icons = attrib_hash64("fe_map_icons"),
                  c_ribbon_indicator = attrib_hash64("ribbon_indicator"), c_ribbon_spline = attrib_hash64("ribbon_spline"),
                  c_prog_action = attrib_hash64("progression_action"), c_prog_group = attrib_hash64("progression_group"),
                  c_prog_handler = attrib_hash64("progression_handler"), c_prog_graph = attrib_hash64("progression_stategraph"),
                  c_prog_state = attrib_hash64("progression_state");
    std::uint64_t t_text = attrib_hash64("EA::Reflection::Text"), t_bool = attrib_hash64("EA::Reflection::Bool"),
                  t_float = attrib_hash64("EA::Reflection::Float"), t_double = attrib_hash64("EA::Reflection::Double"),
                  t_int8 = attrib_hash64("EA::Reflection::Int8"), t_uint8 = attrib_hash64("EA::Reflection::UInt8"),
                  t_int16 = attrib_hash64("EA::Reflection::Int16"), t_uint16 = attrib_hash64("EA::Reflection::UInt16"),
                  t_int32 = attrib_hash64("EA::Reflection::Int32"), t_uint32 = attrib_hash64("EA::Reflection::UInt32"),
                  t_int64 = attrib_hash64("EA::Reflection::Int64"), t_uint64 = attrib_hash64("EA::Reflection::UInt64"),
                  t_refspec = attrib_hash64("Attrib::RefSpec"), t_vaulted = attrib_hash64("AttribSysUtils::tVaultedRefSpec"),
                  t_ref_objective = attrib_hash64("Attrib::Gen::ClassRefSpec_challenge_objective"),
                  t_ref_group = attrib_hash64("Attrib::Gen::ClassRefSpec_challenge_objectives_group"),
                  t_ref_failure = attrib_hash64("Attrib::Gen::ClassRefSpec_challenge_failure_objective"),
                  t_ref_local = attrib_hash64("Attrib::Gen::ClassRefSpec_challenge_local_data"),
                  t_ref_world = attrib_hash64("Attrib::Gen::ClassRefSpec_world"),
                  t_ref_challenges = attrib_hash64("Attrib::Gen::ClassRefSpec_challenges"),
                  t_ref_prog_graph = attrib_hash64("Attrib::Gen::ClassRefSpec_progression_stategraph"),
                  t_location = attrib_hash64("Sk8::Challenge::tLocationID"), t_compiled = attrib_hash64("LuaState::tCompiledLua"),
                  t_objective_def = attrib_hash64("Sk8::Challenge::tObjectiveDefinition"),
                  t_vector3 = attrib_hash64("Math::Vector3"), t_blob = attrib_hash64("Attrib::Blob");
    std::uint64_t name = attrib_hash64("Name"), global_data = attrib_hash64("GlobalData"), title = attrib_hash64("Title"),
                  description = attrib_hash64("Description"), location = attrib_hash64("Location"), world = attrib_hash64("World"),
                  world_stream = attrib_hash64("WorldStream"), challenge_type = attrib_hash64("ChallengeType"),
                  map_tags = attrib_hash64("MapCategoryTags"), objectives = attrib_hash64("Objectives"),
                  objectives_owned = attrib_hash64("ObjectivesOwned"), objectives_killed_it = attrib_hash64("ObjectivesKilledIt"),
                  point_requirement = attrib_hash64("PointRequirement"), killed_it_score = attrib_hash64("KilledItScore"),
                  visual_indicators = attrib_hash64("VisualIndicators"), start_location = attrib_hash64("StartLocation"),
                  ftl_distance = attrib_hash64("FTLMaxFollowDistance"), ftl_end_volume = attrib_hash64("FTLEndVolume"),
                  teleport_exit = attrib_hash64("TeleportExitLocation"), teleporter_trigger = attrib_hash64("TeleporterTrigger"),
                  state_graph = attrib_hash64("StateGraph"), fe_location = attrib_hash64("location"), teams = attrib_hash64("Teams"), debug_only = attrib_hash64("DebugOnly");
    static constexpr std::uint64_t objective_def = 0xE13D9C326E4D98D5ull, // tObjectiveDefinition: the completion predicate (Lua source) + two text slots
        hud_row_type = 0x2B245EC6D20A64AAull,                            // Int16, cChallengeObjective ctor: > 1 = fraction row
        activation_mode = 0xD7332063BE5CC0EBull,                         // eTriggerActivationMode
        display_in_hud = 0x014F34B886D669A4ull,                          // = attrib_hash64("DisplayInHUD") (accessor 0x8264A850)
        hints_first = 0xB053106604767956ull,                             // DoFullCompletionTest 0x82C752A8
        activation_events = 0xE73C9CF0F75A6FCDull,                       // accessor 0x82C5F9E8
        hint_objectives = 0xECAEB8E619A68AF3ull,                         // cChallengeObjective ctor 0x82C726E8
        hint_events = 0xBD96B775B855E129ull, failure_objectives = 0x40D40861DD9A6CC6ull, // Num_FailureObjectives 0x82C5FB90
        event_failures = 0xB69AF085F7A6D275ull,                          // failures with events of their own (challenge_failure_objective records)
        objective_triggers = 0xD4965ED3BD43EC44ull,                      // 14 bools: missions::objective_trigger
        points_valid = 0x41CBF3F0889DE6B3ull, master_objective = 0xBC7D59ECBB20868Dull,
        completion_events = 0xD404BA3319E2C389ull, failure_events = 0x607EC72F932997C1ull,
        reset_on_wipeout = 0x59F6A63F5900A8C9ull, unique_trick_group = 0x70DB0D8920D16EFEull, // local data
        signup_extent = 0x8022BA64CB8E431Dull,                           // 82D54110 -> GenerateLocationActivityBBox
        camera_enabled = 0xA972EAEFC6C106B6ull, camera_location = 0xB4F74CB7A94FC13Bull, camera_direction = 0xD94A3802549310F3ull,
        camera_fov = 0x9BAF23F097645AB2ull, objective_flow = 0xCE53161A0E754F51ull, // tObjectiveFlow {type, count}, getter 82C5FEE0
        ribbon_spline_ref = 0x8D090C8B5931547Aull, ribbon_guid = 0x1AFE1B981FB92727ull, local_data = 0xD7BB2B160CAF8ED6ull,
        w_stream = 0x2A655E8A29C1F642ull, w_render = 0x7E23D10785C43717ull, w_start = 0x3735C5C12E8E7AE1ull, w_is_park = 0x0C54AD24155E3220ull,
        w_parks_tab = 0x887AB7600B7FA9A0ull, w_title = 0x095E1D9778F0C6F4ull, w_park_file = 0x79B248E8469DC5DAull, w_unlock = 0x3A3029D4DCA2E714ull,
        fe_world = 0x7565CD2A80E93A5Eull, fe_loc = 0x61422BD0D7AC4BF6ull, fe_title = 0x174B301910A902C9ull, fe_description = 0x6B0BD2BAE508B742ull,
        listing = 0xE0762EA3F90C9EEBull, listing_order = 0x982BD1EAE2334504ull, filter_source = 0x5604268225257009ull,
        filter_label = 0x6766EFD84D74F4F0ull, filter_helper = 0x5FBB2C3F59FC6F1Aull, category_title = 0x465698DD3CC73CA2ull,
        category_order = 0x1349BB6EC1D1E751ull, map_category = 0x50D9293B818507ECull, // a row's group (ClassRefSpec_map_category)
        listing_headings = 0xEAFE7F250C154184ull,                        // false: headings even over one group (82D0D728 -> 82647EA0)
        action_triggers = 0x40417FF1EFEFD7DBull, group_members = 0xEC1C213BBDBF1A68ull, graph_states = 0x3CB7BA2AFC9BDE42ull,
        state_handlers = 0x2CCC81EDC5EC2AAAull, handler_chunk = 0xC3CD4B4183274819ull;
};
const Keys& keys() {
    static const Keys k;
    return k;
}

// ---------------------------------------------------------------- 1. rows

// One collection, in export.py's row order: the base game's vaults sorted by path, each in export order, then each DLC
// package's (packages sorted by their folder name, as prepare_district.py globs them).
struct Row {
    const AttribDatabase* db{};
    const AttribCollection* c{};
    std::uint32_t vault{};
};
struct VaultRec {
    std::string path;        // "data/db/challengebanks/main"
    int package = -1;        // -1 = the base game, else an index into Model::packages
    const AttribDatabase* db{};
};
struct Package {
    std::string name;            // the pack's folder (Xenia content id), prepare_district.py's package name
    std::filesystem::path big;
    std::string stem;            // ChallengeDb::VaultInfo::package
    bool has_database = false;   // packs without vaults take no part (prepare_district.py globs */collections.jsonl)
    std::unique_ptr<assets::BigArchive> archive;
};
// A Python value() result, as far as the packer tests it (export.py:155).
struct Number {
    enum Kind { none, boolean, integer, real } kind = none;
    double value = 0.0;          // numeric value (a bool as 0 / 1, as Python's int(bool))
    std::uint64_t bits = 0;      // integer payload (two's complement)
    bool is_number() const { return kind != none; }
    bool is_true() const { return kind == boolean && value != 0.0; }
    bool is_int() const { return kind == integer; } // isinstance(v, int) and not isinstance(v, bool)
};

struct Model {
    const assets::ChallengeDb* cdb{};
    std::vector<Package> packages;
    std::vector<VaultRec> vaults;
    std::vector<Row> rows;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> package_rows; // per package: [first, last) in rows
    std::uint32_t base_rows = 0;
    struct PairHash {
        std::size_t operator()(const std::pair<std::uint64_t, std::uint64_t>& p) const noexcept {
            return static_cast<std::size_t>(p.first * 0x9E3779B97F4A7C15ull ^ p.second);
        }
    };
    std::unordered_map<std::pair<std::uint64_t, std::uint64_t>, std::vector<std::uint32_t>, PairHash> index;
    assets::NameTable report_names; // the vaults' summary reports (collection names), added once the archives are open
    mutable std::unordered_map<std::uint64_t, std::string> name_cache;
    mutable std::unordered_map<std::uint64_t, std::vector<int>> chain_cache;

    int package_of(int row) const { return vaults[rows[static_cast<std::size_t>(row)].vault].package; }
    const std::string& vault_of(int row) const { return vaults[rows[static_cast<std::size_t>(row)].vault].path; }
    const AttribCollection& col(int row) const { return *rows[static_cast<std::size_t>(row)].c; }
    // export.py finalize: row['id'] = vault + '::' + class id + '/' + key.
    std::string id(int row) const { return vault_of(row) + "::" + hex16(col(row).class_key) + "/" + hex16(col(row).key); }

    // export.py Catalog.name: the string a key hashes from, else Hash_<key>. The vaults' own name tables (summary report, pool
    // strings, Text values) stand in for the export's candidate list.
    std::string name(std::uint64_t key, int row_hint = -1) const {
        if (!key) return {};
        if (const auto* s = report_names.find(key)) return *s;
        if (row_hint >= 0)
            if (const auto* s = rows[static_cast<std::size_t>(row_hint)].db->names().find(key)) return *s;
        if (const auto it = name_cache.find(key); it != name_cache.end()) return it->second;
        std::string out = assets::attrib_hex_name(key);
        for (const auto& v : vaults)
            if (const auto* s = v.db->names().find(key)) {
                out = *s;
                break;
            }
        name_cache.emplace(key, out);
        return out;
    }
    std::string row_name(int row) const { return name(col(row).key, row); }

    // export.py derive.target (line 618): the collection a (class, key) reference from `context` names. `scope` is the DLC
    // package whose rows take part beside the base game's (-1: the base export alone; export_dlc_missions.py derives each
    // package over base + package rows). An explicit vault wins, then the context's own vault, then the main challenge /
    // progression banks and skatercollections, then the other vaults by path.
    int target(std::uint64_t cls, std::uint64_t key, int context, std::string_view vault_name, int scope) const {
        if (!key) return -1;
        const auto it = index.find({cls, key});
        if (it == index.end()) return -1;
        const auto in_scope = [&](std::uint32_t r) {
            const int p = vaults[rows[r].vault].package;
            return p < 0 || p == scope;
        };
        if (!vault_name.empty()) {
            std::string normalized = "data/db/" + lower(vault_name);
            std::replace(normalized.begin(), normalized.end(), '\\', '/');
            if (normalized.ends_with(".vlt")) normalized.resize(normalized.size() - 4);
            for (const auto r : it->second)
                if (in_scope(r) && vaults[rows[r].vault].path == normalized) return static_cast<int>(r);
        }
        if (context >= 0) {
            const auto own = rows[static_cast<std::size_t>(context)].vault;
            for (const auto r : it->second)
                if (in_scope(r) && rows[r].vault == own) return static_cast<int>(r);
        }
        static constexpr std::string_view priority[] = {"data/db/challengebanks/main", "data/db/progressionbanks/main", "data/db/skatercollections"};
        int best = -1;
        std::pair<int, std::string_view> best_rank{};
        for (const auto r : it->second) {
            if (!in_scope(r)) continue;
            const std::string_view path = vaults[rows[r].vault].path;
            int rank = 3;
            for (int i = 0; i < 3; ++i)
                if (path == priority[i]) rank = i;
            const std::pair<int, std::string_view> key_rank{rank, path};
            if (best < 0 || key_rank < best_rank) {
                best = static_cast<int>(r);
                best_rank = key_rank;
            }
        }
        return best;
    }
    // export.py derive.resolved (line 637): the row and its parents, child first.
    const std::vector<int>& chain(int row, int scope) const {
        const std::uint64_t cache_key = (std::uint64_t(static_cast<std::uint32_t>(row)) << 8) | std::uint64_t(scope + 1);
        if (const auto it = chain_cache.find(cache_key); it != chain_cache.end()) return it->second;
        std::vector<int> out;
        int at = row;
        while (at >= 0 && std::find(out.begin(), out.end(), at) == out.end()) {
            out.push_back(at);
            const auto& c = col(at);
            if (!c.parent) break;
            at = target(c.class_key, c.parent, at, {}, scope);
        }
        return chain_cache.emplace(cache_key, std::move(out)).first->second;
    }
    struct Field {
        const AttribValue* value{};
        int owner = -1; // the row that supplied it
        explicit operator bool() const { return value != nullptr; }
    };
    // compact_fields: the field through the inheritance chain.
    Field field(int row, std::uint64_t key, int scope) const {
        if (row < 0) return {};
        for (const int r : chain(row, scope))
            if (const auto* v = col(r).own(key)) return {v, r};
        return {};
    }
    Field own(int row, std::uint64_t key) const { // prepare_district.py fid(): the row's own field
        if (row < 0) return {};
        if (const auto* v = col(row).own(key)) return {v, row};
        return {};
    }
    // The row's own fields in export.py's dict order: layout fields, then entries; a field stored twice keeps its first place
    // and its last value.
    static std::vector<const AttribValue*> own_fields(const AttribCollection& c) {
        std::vector<const AttribValue*> out;
        for (const auto& v : c.values) {
            const auto at = std::find_if(out.begin(), out.end(), [&](const AttribValue* o) { return o->field == v.field; });
            if (at == out.end()) out.push_back(&v);
            else *at = &v;
        }
        return out;
    }
    // The chain's fields, child first, one per key (derive.resolved's `fields`).
    std::vector<Field> all_fields(int row, int scope) const {
        std::vector<Field> out;
        std::unordered_set<std::uint64_t> seen;
        for (const int r : chain(row, scope))
            for (const auto* v : own_fields(col(r)))
                if (seen.insert(v->field).second) out.push_back({v, r});
        return out;
    }
};

std::vector<Bytes> items_of(const AttribValue& v) {
    if (v.array) return v.array->items;
    return {v.raw};
}
std::string text_of(const Model::Field& f) {
    const auto& k = keys();
    if (!f || f.value->array || f.value->type != k.t_text || f.value->raw.size() < 4) return {};
    return heap_string(f.value->heap, be32(f.value->raw, 0));
}
bool is_text(const Model::Field& f) { return f && !f.value->array && f.value->type == keys().t_text; }
// export.py value(): the scalar numeric types (a non-finite float is not a number there).
Number number_of(const AttribValue& v, Bytes raw) {
    const auto& k = keys();
    Number n;
    const auto need = [&](std::size_t bytes) { return raw.size() >= bytes; };
    const auto integer = [&](std::int64_t value) {
        n.kind = Number::integer;
        n.value = static_cast<double>(value);
        n.bits = static_cast<std::uint64_t>(value);
    };
    if (v.type == k.t_bool && need(1)) {
        n.kind = Number::boolean;
        n.value = raw[0] ? 1.0 : 0.0;
    } else if (v.type == k.t_float && need(4)) {
        const float f = bef(raw, 0);
        if (std::isfinite(f)) {
            n.kind = Number::real;
            n.value = f;
        }
    } else if (v.type == k.t_double && need(8)) {
        const double d = std::bit_cast<double>(be64(raw, 0));
        if (std::isfinite(d)) {
            n.kind = Number::real;
            n.value = d;
        }
    } else if (v.type == k.t_int8 && need(1)) integer(static_cast<std::int8_t>(raw[0]));
    else if (v.type == k.t_uint8 && need(1)) integer(raw[0]);
    else if (v.type == k.t_int16 && need(2)) integer(static_cast<std::int16_t>(static_cast<std::uint16_t>(raw[0] << 8 | raw[1])));
    else if (v.type == k.t_uint16 && need(2)) integer(raw[0] << 8 | raw[1]);
    else if (v.type == k.t_int32 && need(4)) integer(static_cast<std::int32_t>(be32(raw, 0)));
    else if (v.type == k.t_uint32 && need(4)) integer(be32(raw, 0));
    else if (v.type == k.t_int64 && need(8)) integer(static_cast<std::int64_t>(be64(raw, 0)));
    else if (v.type == k.t_uint64 && need(8)) {
        n.kind = Number::integer;
        n.bits = be64(raw, 0);
        n.value = static_cast<double>(n.bits);
    }
    return n;
}
Number number_of(const Model::Field& f) {
    if (!f || f.value->array) return {};
    return number_of(*f.value, f.value->raw);
}
// export.py value(): a value that decodes to a typed reference {class_id, key[, vault]}.
struct TypedRef {
    std::uint64_t cls{}, key{};
    std::string vault; // tVaultedRefSpec only
};
std::optional<TypedRef> typed_ref(const AttribValue& v, Bytes raw) {
    const auto& k = keys();
    if ((v.type == k.t_refspec || v.type == k.t_vaulted) && raw.size() >= 24) {
        TypedRef r{be64(raw, 0), be64(raw, 8), {}};
        if (v.type == k.t_vaulted && raw.size() >= 32) r.vault = heap_string(v.heap, be32(raw, 24));
        return r;
    }
    if (raw.size() < 8) return std::nullopt;
    // Attrib::Gen::ClassRefSpec_<class>: the class is the type's, the key the first u64 (the classes this build follows).
    if (v.type == k.t_ref_objective) return TypedRef{k.c_objective, be64(raw, 0), {}};
    if (v.type == k.t_ref_group) return TypedRef{k.c_group, be64(raw, 0), {}};
    if (v.type == k.t_ref_failure) return TypedRef{k.c_failure, be64(raw, 0), {}};
    if (v.type == k.t_ref_local) return TypedRef{k.c_local, be64(raw, 0), {}};
    if (v.type == k.t_ref_world) return TypedRef{k.c_world, be64(raw, 0), {}};
    if (v.type == k.t_ref_challenges) return TypedRef{k.c_challenges, be64(raw, 0), {}};
    if (v.type == k.t_ref_prog_graph) return TypedRef{k.c_prog_graph, be64(raw, 0), {}};
    return std::nullopt;
}
// The key of a reference value whatever its class (ClassRefSpec_* and RefSpec alike): prepare_district.py reads value['key'].
std::uint64_t ref_key(const AttribValue& v, Bytes raw) {
    const auto& k = keys();
    if ((v.type == k.t_refspec || v.type == k.t_vaulted) && raw.size() >= 24) return be64(raw, 8);
    return raw.size() >= 8 ? be64(raw, 0) : 0; // ClassRefSpec_*: {key, 0}
}
std::string location_name(const Model::Field& f) { // Sk8::Challenge::tLocationID: {name pointer, ...}
    if (!f || f.value->array || f.value->type != keys().t_location || f.value->raw.size() < 4) return {};
    return heap_string(f.value->heap, be32(f.value->raw, 0));
}

// The packs (sorted by their folder name, as prepare_district.py globs the package folders) and which of them hold vaults.
Model init_model(const assets::ChallengeDb& db, const RetailCatalogOptions& options, std::vector<std::string>& warnings) {
    Model m;
    m.cdb = &db;
    for (const auto& big : options.dlc_bigs) {
        Package p;
        p.name = big.parent_path().filename().string();
        p.big = big;
        p.stem = big.stem().string();
        m.packages.push_back(std::move(p));
    }
    std::stable_sort(m.packages.begin(), m.packages.end(), [](const Package& a, const Package& b) { return a.name < b.name; });
    for (const auto& info : db.vaults()) {
        if (info.package.empty()) continue;
        const auto it = std::find_if(m.packages.begin(), m.packages.end(), [&](const Package& p) { return p.stem == info.package; });
        if (it != m.packages.end()) it->has_database = true;
        else warnings.push_back("vault of a pack that was not given: " + info.path + " (" + info.package + ")");
    }
    return m;
}
// Every vault's collections as rows (does not touch Model::packages beyond reading them: load_spatial runs beside it).
void load_rows(Model& m, unsigned workers, std::vector<std::string>& warnings) {
    const auto& db = *m.cdb;
    const auto& infos = db.vaults();
    // every vault, parsed in parallel (ChallengeDb parses a vault once, under std::call_once)
    std::vector<const AttribDatabase*> parsed(infos.size());
    parallel_for(infos.size(), workers, [&](std::size_t i) { parsed[i] = db.vault(infos[i].path); });
    struct Sorted {
        std::size_t info;
        int package;
        std::vector<std::string_view> parts;
    };
    std::vector<Sorted> order;
    for (std::size_t i = 0; i < infos.size(); ++i) {
        if (!parsed[i]) {
            warnings.push_back("vault does not parse: " + infos[i].path);
            continue;
        }
        int package = -1;
        if (!infos[i].package.empty()) {
            for (std::size_t p = 0; p < m.packages.size(); ++p)
                if (m.packages[p].stem == infos[i].package) {
                    package = static_cast<int>(p);
                    break;
                }
            if (package < 0) continue;
        }
        order.push_back({i, package, split(infos[i].path, '/')});
    }
    // export.py parse_vaults: sorted(rglob('*.vlt')) compares paths part by part
    std::stable_sort(order.begin(), order.end(), [](const Sorted& a, const Sorted& b) {
        if (a.package != b.package) return a.package < b.package;
        return a.parts < b.parts;
    });
    m.package_rows.assign(m.packages.size(), {0u, 0u});
    for (const auto& s : order) {
        const auto vault = static_cast<std::uint32_t>(m.vaults.size());
        m.vaults.push_back({infos[s.info].path, s.package, parsed[s.info]});
        const auto first = static_cast<std::uint32_t>(m.rows.size());
        for (const auto& c : parsed[s.info]->collections()) m.rows.push_back({parsed[s.info], &c, vault});
        const auto last = static_cast<std::uint32_t>(m.rows.size());
        if (s.package < 0) m.base_rows = last;
        else {
            auto& range = m.package_rows[static_cast<std::size_t>(s.package)];
            if (range.first == range.second) range.first = first;
            range.second = last;
        }
    }
    for (std::uint32_t r = 0; r < m.rows.size(); ++r) m.index[{m.rows[r].c->class_key, m.rows[r].c->key}].push_back(r);
}

// ---------------------------------------------------------------- 2. spatial data

inline constexpr std::uint32_t kArenaProcessor = 0xAB329A6A; // ATOC processor of a Sim RW4 arena (arenas.py)
inline constexpr std::uint32_t kVolumeSet = 0x00EB0019, kVolumeLink = 0x00EB000A, kRwVolume = 0x00080001, kLocationTable = 0x00EB0009,
                               kSplineTable = 0x00EB0021, kSplineData = 0x00EB0004, kWorldScriptTable = 0x00EB0029, kVolumeSetMagic = 0x46DB86E5;

// One trigger volume as tools/asset_pipeline/map_volumes.py + export.py mission_volumes() describe it. The box is composed in
// double precision exactly as the Python does (the packed floats are the rounded doubles).
struct Trigger {
    std::uint64_t id{};
    std::string name;  // short name: the authored name up to "_0x<hex>"
    std::string group; // the stream's directory name, lower case
    bool shape = false, matches_aabb = false;
    std::array<double, 3> center{}, half{};
    std::array<std::array<double, 3>, 3> axes{};
    double fatness = 0.0;
    bool supported() const { return shape && matches_aabb && fatness == 0.0; } // prepare_district.py:307
};
struct MissionLocator {
    std::string group, name; // group lower case
    std::array<float, 16> matrix{};
    std::vector<std::array<float, 16>> slots;
};
struct MissionSpline {
    std::string group;
    std::uint64_t guid{};
    std::vector<std::array<float, 16>> segments;
};
struct MissionWorldScript {
    std::string group;
    missions::Mission::WorldScript script;
};
struct Locator {
    std::string district, name;
    Matrix matrix{};
    std::vector<std::array<float, 16>> slots; // ==== career story ==== its position slots (see arrival())
    bool rx2 = true;
};
struct ArenaDictEntry {
    std::uint32_t ptr{}, size{}, type{};
};
bool is_arena(Bytes a) {
    static constexpr std::uint8_t magic[7] = {0x89, 'R', 'W', '4', 'x', 'b', '2'};
    return a.size() >= 0x34 && std::equal(std::begin(magic), std::end(magic), a.begin());
}
std::vector<ArenaDictEntry> arena_dictionary(Bytes a) {
    if (!is_arena(a)) throw std::runtime_error("not an Xbox RW4 arena");
    const std::uint32_t count = be32(a, 0x20), table = be32(a, 0x30);
    if (std::uint64_t(table) + 24ull * count > a.size()) throw std::runtime_error("truncated arena dictionary");
    std::vector<ArenaDictEntry> out(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t at = table + 24u * std::size_t{i};
        out[i] = {be32(a, at), be32(a, at + 8), be32(a, at + 20)};
    }
    return out;
}
// map_volumes.short_name: `tut_sksc_reset_vol01_0x...:0x...::[...]_HighLOD` -> `tut_sksc_reset_vol01`.
std::string short_volume_name(std::string_view name) {
    for (std::size_t at = name.find("_0x"); at != std::string_view::npos; at = name.find("_0x", at + 1))
        if (at + 3 < name.size() && std::isxdigit(static_cast<unsigned char>(name[at + 3]))) return std::string(name.substr(0, at));
    return std::string(name);
}
// export.py mission_volumes (line 383) over map_volumes._box / _matches_aabb.
void arena_triggers(Bytes a, const std::vector<ArenaDictEntry>& dict, std::string_view group, std::vector<Trigger>& out) {
    for (const auto& set : dict) {
        if (set.type != kVolumeSet) continue;
        const std::size_t base = set.ptr;
        if (base + std::uint64_t(set.size) > a.size() || set.size < 20) throw std::runtime_error("truncated mission volume set");
        const std::uint32_t magic = be32(a, base), count = be32(a, base + 4), count2 = be32(a, base + 8), items = be32(a, base + 12);
        if (magic != kVolumeSetMagic || count != count2 || std::uint64_t(items) + std::uint64_t(count) * 240 > set.size)
            throw std::runtime_error("invalid mission volume set header");
        for (std::uint32_t index = 0; index < count; ++index) {
            const std::size_t at = base + items + std::size_t{index} * 240;
            std::array<double, 16> m{};
            for (std::size_t i = 0; i < 16; ++i) m[i] = bef(a, at + 4 * i);
            std::array<double, 3> lo{}, hi{};
            for (std::size_t i = 0; i < 3; ++i) {
                lo[i] = bef(a, at + 64 + 4 * i);
                hi[i] = bef(a, at + 80 + 4 * i);
            }
            Trigger t;
            t.id = be64(a, at + 184);
            const std::uint32_t link = be32(a, at + 220), name_offset = be32(a, at + 224);
            {
                const std::size_t from = base + name_offset, limit = base + set.size;
                if (from >= limit) throw std::runtime_error("trigger volume name outside its record");
                const auto* begin = a.data() + from;
                const auto* end = std::find(begin, a.data() + limit, std::uint8_t{0});
                if (end == a.data() + limit) throw std::runtime_error("unterminated trigger volume name");
                t.name = short_volume_name(latin1_to_utf8({reinterpret_cast<const char*>(begin), static_cast<std::size_t>(end - begin)}));
            }
            t.group = std::string(group);
            // the shape: item -> 0x00EB000A link record -> its first word names the box volume (0x00080001, type 4)
            [&] {
                if (link >= dict.size() || dict[link].type != kVolumeLink) return;
                if (std::uint64_t(dict[link].ptr) + 4 > a.size()) return;
                const std::uint32_t box = be32(a, dict[link].ptr);
                if (box >= dict.size() || dict[box].type != kRwVolume) return;
                const std::size_t b = dict[box].ptr;
                if (dict[box].size < 96 || b + std::uint64_t(dict[box].size) > a.size()) return;
                if (be32(a, b + 64) != 4) return; // not a box
                std::array<std::array<double, 3>, 3> rows{};
                std::array<double, 3> centre{}, half{};
                for (std::size_t r = 0; r < 3; ++r)
                    for (std::size_t c = 0; c < 3; ++c) rows[r][c] = bef(a, b + 16 * r + 4 * c);
                for (std::size_t c = 0; c < 3; ++c) {
                    centre[c] = bef(a, b + 48 + 4 * c);
                    half[c] = bef(a, b + 68 + 4 * c);
                }
                const double fatness = bef(a, b + 80);
                for (const auto& row : rows)
                    for (const double v : row)
                        if (!std::isfinite(v)) return;
                for (std::size_t c = 0; c < 3; ++c)
                    if (!std::isfinite(centre[c]) || !std::isfinite(half[c])) return;
                if (!std::isfinite(fatness) || (std::min)({half[0], half[1], half[2]}) < 0 || fatness < 0) return;
                // Row vectors: world = local * M_box * M_item (sums in Python's order: ((0 + a) + b) + c).
                for (std::size_t r = 0; r < 3; ++r)
                    for (std::size_t c = 0; c < 3; ++c) {
                        double sum = 0.0;
                        for (std::size_t k = 0; k < 3; ++k) sum += rows[r][k] * m[k * 4 + c];
                        t.axes[r][c] = sum;
                    }
                for (std::size_t c = 0; c < 3; ++c) {
                    double sum = 0.0;
                    for (std::size_t k = 0; k < 3; ++k) sum += centre[k] * m[k * 4 + c];
                    t.center[c] = sum + m[12 + c];
                }
                for (const auto& axis : t.axes) {
                    double sum = 0.0;
                    for (const double v : axis) sum += v * v;
                    if (std::abs(std::sqrt(sum) - 1.0) > 1e-3) return; // "Trigger box axes are not orthonormal"
                }
                t.half = half;
                t.fatness = fatness;
                t.shape = true;
                // The authored bounds only prove that the link names the right box: the same centre (0.25 m). They are the original
                // shape's; the stored box was fitted to it, turned a little, and can reach past them (photo_indu_06_spotvolume_02: 2.2 m).
                t.matches_aabb = true;
                for (std::size_t c = 0; c < 3; ++c)
                    if (!(std::abs(t.center[c] - (lo[c] + hi[c]) / 2) <= 0.25)) t.matches_aabb = false;
            }();
            out.push_back(std::move(t));
        }
    }
}
// export.py location_records (line 569): 0x00EB0009 tables with the 4x4 matrix as stored and the spawn slots (+0x60 count,
// +0x64 pointer, 112-byte slots: FTL / film / photo start positions).
template <class Emit> void arena_locations(Bytes a, const std::vector<ArenaDictEntry>& dict, const Emit& emit) {
    for (const auto& t : dict) {
        if (t.type != kLocationTable) continue;
        const std::size_t base = t.ptr;
        const std::uint32_t n = be32(a, base), start = be32(a, base + 12), end = be32(a, base + 16);
        if (start != 32 || std::uint64_t(end) != std::uint64_t(start) + std::uint64_t(n) * 128 || end > t.size || base + std::uint64_t(t.size) > a.size())
            throw std::runtime_error("invalid EB0009 locator table");
        for (std::uint32_t j = 0; j < n; ++j) {
            const std::size_t at = base + start + std::size_t{j} * 128;
            const std::uint32_t pointer = be32(a, at + 104);
            if (pointer < end || pointer >= t.size) throw std::runtime_error("locator name pointer outside string pool");
            const auto* begin = a.data() + base + pointer;
            const auto* limit = a.data() + base + t.size;
            const auto* stop = std::find(begin, limit, std::uint8_t{0});
            if (stop == limit) throw std::runtime_error("unterminated locator name");
            std::array<float, 16> matrix{};
            for (std::size_t i = 0; i < 16; ++i) matrix[i] = bef(a, at + 4 * i);
            const std::uint32_t slot_count = be32(a, at + 0x60), slot_pointer = be32(a, at + 0x64);
            if (slot_count > 64) throw std::runtime_error("locator spawn slot count exceeds the retail limit");
            std::vector<std::array<float, 16>> slots;
            if (slot_count) {
                if (std::uint64_t(slot_pointer) + std::uint64_t(slot_count) * 112 > t.size) throw std::runtime_error("locator spawn slots outside arena");
                for (std::uint32_t s = 0; s < slot_count; ++s) {
                    std::array<float, 16> slot{};
                    for (std::size_t i = 0; i < 16; ++i) slot[i] = bef(a, base + slot_pointer + std::size_t{s} * 112 + 4 * i);
                    slots.push_back(slot);
                }
            }
            emit(std::string(reinterpret_cast<const char*>(begin), static_cast<std::size_t>(stop - begin)), matrix, std::move(slots));
        }
    }
}
// export.py spline_records (line 550): 0x00EB0021 records, cubic segments (a, b, c, d) in world space.
void arena_splines(Bytes a, const std::vector<ArenaDictEntry>& dict, std::string_view group, std::vector<MissionSpline>& out) {
    for (const auto& t : dict) {
        if (t.type != kSplineTable) continue;
        const std::size_t base = t.ptr;
        const std::uint32_t count = be32(a, base), headers = be32(a, base + 8);
        for (std::uint32_t j = 0; j < count; ++j) {
            const std::size_t h = base + headers + std::size_t{j} * 64;
            MissionSpline s;
            s.group = std::string(group);
            s.guid = be64(a, h + 8);
            const std::uint32_t segments = (std::min)(be32(a, h + 52), 64u), payload = be32(a, h + 56);
            if (std::uint64_t(payload) + std::uint64_t(segments) * 64 > t.size) throw std::runtime_error("spline coefficient table out of range");
            for (std::uint32_t k = 0; k < segments; ++k) {
                std::array<float, 16> segment{};
                for (std::size_t i = 0; i < 16; ++i) segment[i] = bef(a, base + payload + std::size_t{k} * 64 + 4 * i);
                s.segments.push_back(segment);
            }
            out.push_back(std::move(s));
        }
    }
}
// Where a grind spline of the arena starts, as Spline.GetTransform(id, 0) gives it (828A7988 -> 82D01D88): z = its direction, x = up x z,
// y = z x x; the identity for an unknown id.
std::array<float, 16> spline_start(Bytes a, const std::vector<ArenaDictEntry>& dict, std::uint64_t id) {
    for (const auto& t : dict) {
        if (t.type != kSplineData) continue;
        const std::uint32_t rails = be32(a, t.ptr) & 0xFFFF, table = be32(a, t.ptr + 8);
        for (std::uint32_t r = 0; r < rails; ++r) {
            const std::size_t at = t.ptr + std::size_t{table} + std::size_t{r} * 32;
            if (be64(a, at) != id) continue;
            const std::size_t segment = t.ptr + std::size_t{be32(a, at + 20)}; // a t^3 + b t^2 + c t + d
            std::array<float, 3> z{bef(a, segment + 32), bef(a, segment + 36), bef(a, segment + 40)};
            const float length = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
            if (!(length > 0.f)) return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, bef(a, segment + 48), bef(a, segment + 52), bef(a, segment + 56), 1};
            for (auto& v : z) v /= length;
            const std::array<float, 3> x{z[2], 0.f, -z[0]}, y{z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
            return {x[0], x[1], x[2], 0, y[0], y[1], y[2], 0, z[0], z[1], z[2], 0, bef(a, segment + 48), bef(a, segment + 52), bef(a, segment + 56), 1};
        }
    }
    return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
}
// The world script instances of a group (type 0x00EB0029, RECOVERED 82D031D0; research/PRESENTATION_DIRECTOR.md): their id, the state
// graphs their commands start and the splines they name.
void arena_world_scripts(Bytes a, const std::vector<ArenaDictEntry>& dict, std::string_view group, std::vector<MissionWorldScript>& out) {
    static constexpr std::uint32_t on_command = 0x04F69D49; // FNV-1 32 of "oncommand"
    for (const auto& t : dict) {
        if (t.type != kWorldScriptTable) continue;
        const std::size_t base = t.ptr;
        const std::uint32_t count = be32(a, base + 8), first = be32(a, base + 0x20);
        if (std::uint64_t(first) + std::uint64_t(count) * 0x90 > t.size) throw std::runtime_error("world script table out of range");
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::size_t at = base + first + std::size_t{i} * 0x90;
            MissionWorldScript s;
            s.group = std::string(group);
            s.script.id = be64(a, at + 0x68);
            const std::uint32_t graphs = be32(a, at + 0x7C), graph_count = be32(a, at + 0x80), lists = be32(a, at + 0x84), list_count = be32(a, at + 0x88);
            if (std::uint64_t(graphs) + std::uint64_t(graph_count) * 16 > t.size || std::uint64_t(lists) + std::uint64_t(list_count) * 16 > t.size)
                throw std::runtime_error("world script references out of range");
            for (std::uint32_t k = 0; k < graph_count; ++k) {
                const std::size_t g = base + graphs + std::size_t{k} * 16;
                if (be32(a, g + 8) == on_command) s.script.commands[be32(a, g + 12)] = be64(a, g);
            }
            const auto text = [&](std::size_t name) { return heap_string(a.subspan(base, t.size), be32(a, name)); };
            for (std::uint32_t k = 0; k < list_count; ++k) { // {name, entries, count, 0}, an entry {id, type, name}: self.Model.Spline[1..]
                const std::size_t list = base + lists + std::size_t{k} * 16;
                const std::uint32_t entries = be32(a, list + 4), n = be32(a, list + 8);
                if (std::uint64_t(entries) + std::uint64_t(n) * 16 > t.size) throw std::runtime_error("world script list out of range");
                for (std::uint32_t e = 0; text(list) == "Model" && e < n; ++e) {
                    const std::size_t entry = base + entries + std::size_t{e} * 16;
                    if (const auto id = be64(a, entry); text(entry + 12) == "Spline") s.script.splines.emplace_back(id, spline_start(a, dict, id));
                }
            }
            out.push_back(std::move(s));
        }
    }
}
struct ArchiveScan {
    std::vector<Trigger> triggers;
    std::vector<MissionLocator> locators;
    std::vector<MissionSpline> splines;
    std::vector<MissionWorldScript> scripts;
    std::vector<std::string> warnings;
};
// Every Sim arena of every stream directory of one archive (arenas.big_arenas: the directories sorted by path, each
// directory's cSim_*.xsf in archive order, an arena once per directory).
//  `global_only`: read only cSim_Global.xsf (HOST limit, the base world streams: see build_retail_catalog).
//  `mission_data`: 0 = volumes only; 1 = also locations and splines for every directory (missions.big, as export.py);
//                  2 = for directories under data/content/missions/ (a DLC pack), the splines for its world streams too (the lines of the Art
//                  Gallery's Own the Lot are in the world's cells; the three big districts have none).
ArchiveScan scan_archive(const assets::BigArchive& big, bool global_only, int mission_data, unsigned workers) {
    std::map<std::string, std::vector<const assets::BigEntry*>> by_dir;
    for (const auto& e : big.entries()) by_dir[dir_name(e.path)].push_back(&e);
    struct Job {
        const std::string* dir;
        const std::vector<const assets::BigEntry*>* entries;
        const assets::BigEntry* table;
        ArchiveScan result;
    };
    std::vector<Job> jobs;
    for (const auto& [dir, entries] : by_dir) {
        const assets::BigEntry* table = nullptr;
        for (const auto* e : entries)
            if (e->path.ends_with("_Sim.xst")) {
                table = e;
                break;
            }
        if (table) jobs.push_back({&dir, &entries, table, {}});
    }
    const std::string archive_name = big.path().filename().string();
    parallel_for(jobs.size(), workers, [&](std::size_t j) {
        auto& job = jobs[j];
        auto& result = job.result;
        const std::string group = lower(file_name(*job.dir));
        const bool with_locations = mission_data == 1 || (mission_data == 2 && lower(*job.dir).find("/missions/") != std::string::npos);
        try {
            const auto atoc = assets::parse_atoc(big.read(*job.table));
            std::unordered_map<std::uint64_t, const assets::AtocRecord*> records;
            for (const auto& r : atoc.records) records[r.asset_id] = &r;
            std::unordered_set<std::uint64_t> seen;
            for (const auto* e : *job.entries) {
                const std::string name = file_name(e->path);
                if (!name.starts_with("cSim_") || !name.ends_with(".xsf")) continue;
                if (global_only && name != "cSim_Global.xsf") continue;
                const auto bytes = big.read(*e);
                const auto cell = assets::parse_sfil(bytes);
                for (const auto& slot : cell.entries) {
                    const auto rec = records.find(slot.asset_id);
                    if (rec == records.end() || rec->second->processor_id != kArenaProcessor || !seen.insert(slot.asset_id).second) continue;
                    try {
                        const auto data = assets::decode_sfil_asset(bytes, slot, rec->second->total_size);
                        if (!is_arena(data)) continue;
                        const auto dict = arena_dictionary(data);
                        arena_triggers(data, dict, group, result.triggers);
                        try {
                            if (mission_data) arena_splines(data, dict, group, result.splines);
                        } catch (const std::exception& error) {
                            result.warnings.push_back(archive_name + ":" + *job.dir + " splines: " + error.what());
                        }
                        if (!with_locations) continue;
                        try {
                            arena_locations(data, dict, [&](std::string locator, const std::array<float, 16>& matrix, std::vector<std::array<float, 16>> slots) {
                                result.locators.push_back({group, std::move(locator), matrix, std::move(slots)});
                            });
                        } catch (const std::exception& error) {
                            result.warnings.push_back(archive_name + ":" + *job.dir + " locations: " + error.what());
                        }
                        try {
                            arena_world_scripts(data, dict, group, result.scripts);
                        } catch (const std::exception& error) {
                            result.warnings.push_back(archive_name + ":" + *job.dir + " world scripts: " + error.what());
                        }
                    } catch (const std::exception& error) {
                        result.warnings.push_back(archive_name + ":" + *job.dir + " arena " + hex16(slot.asset_id) + ": " + error.what());
                    }
                }
            }
        } catch (const std::exception& error) {
            result.warnings.push_back(archive_name + ":" + *job.dir + ": " + error.what());
        }
    });
    ArchiveScan out;
    for (auto& job : jobs) {
        std::move(job.result.triggers.begin(), job.result.triggers.end(), std::back_inserter(out.triggers));
        std::move(job.result.locators.begin(), job.result.locators.end(), std::back_inserter(out.locators));
        std::move(job.result.splines.begin(), job.result.splines.end(), std::back_inserter(out.splines));
        std::move(job.result.scripts.begin(), job.result.scripts.end(), std::back_inserter(out.scripts));
        std::move(job.result.warnings.begin(), job.result.warnings.end(), std::back_inserter(out.warnings));
    }
    return out;
}

// export_dlc.py loc_records: <Location><Name>N</Name>...<Transform>16 comma separated numbers</Transform>.
std::vector<Locator> parse_loc_xml(std::string_view xml, const std::string& district) {
    std::vector<Locator> out;
    std::size_t at = 0;
    for (;;) {
        const auto open = xml.find("<Location>", at);
        if (open == std::string_view::npos) break;
        std::size_t p = open + 10;
        at = p;
        while (p < xml.size() && std::isspace(static_cast<unsigned char>(xml[p]))) ++p;
        if (xml.substr(p, 6) != "<Name>") continue;
        const auto name_end = xml.find("</Name>", p + 6);
        if (name_end == std::string_view::npos) break;
        const auto transform = xml.find("<Transform>", name_end);
        if (transform == std::string_view::npos) break;
        const auto transform_end = xml.find("</Transform>", transform);
        if (transform_end == std::string_view::npos) break;
        Locator l;
        l.district = district;
        l.name = std::string(xml.substr(p + 6, name_end - p - 6));
        l.rx2 = false;
        std::size_t count = 0;
        for (const auto part : split(xml.substr(transform + 11, transform_end - transform - 11), ',')) {
            const std::string number = trim(part);
            double v = 0.0;
            const auto r = std::from_chars(number.data(), number.data() + number.size(), v);
            if (r.ec != std::errc{} || count >= 16) {
                count = 99;
                break;
            }
            l.matrix[count++] = v;
        }
        at = transform_end + 12;
        if (count == 16) out.push_back(std::move(l));
    }
    return out;
}
std::vector<Locator> rx2_locators(Bytes arena, const std::string& district) {
    std::vector<Locator> out;
    if (!is_arena(arena)) return out;
    arena_locations(arena, arena_dictionary(arena), [&](std::string name, const std::array<float, 16>& matrix, std::vector<std::array<float, 16>> slots) {
        Locator l;
        l.district = district;
        l.name = std::move(name);
        for (std::size_t i = 0; i < 16; ++i) l.matrix[i] = matrix[i];
        l.slots = std::move(slots);
        out.push_back(std::move(l));
    });
    return out;
}
// Python round(x, 4) of every matrix value, as the key export_dlc.py dedupes a pack's locators by.
std::string rounded_key(const Locator& l) {
    std::string out = lower(l.district) + "\n" + lower(l.name);
    char buf[64];
    for (const double v : l.matrix) {
        std::snprintf(buf, sizeof buf, "|%.4f", v);
        out += std::strcmp(buf, "|-0.0000") == 0 ? "|0.0000" : buf; // -0.0 == 0.0 in the Python tuple
    }
    return out;
}

struct Spatial {
    std::vector<Trigger> base_triggers;                 // missions.big groups, then the base world streams
    std::vector<std::vector<Trigger>> package_triggers; // per package
    std::unordered_map<std::uint64_t, const Trigger*> trigger_index; // prepare_district.py triggers_index(): every volume by id
    std::unordered_map<std::string, std::vector<const Trigger*>> group_triggers_base;
    std::vector<std::unordered_map<std::string, std::vector<const Trigger*>>> group_triggers_package;
    std::vector<MissionLocator> mission_locators;
    std::vector<MissionSpline> mission_splines;
    std::vector<MissionWorldScript> mission_scripts;
    std::unordered_map<std::string, std::vector<const MissionLocator*>> mission_locators_by_group;
    std::map<std::pair<std::string, std::uint64_t>, const MissionSpline*> mission_splines_by_key;
    std::vector<Locator> base_locators;                      // content/global_locators/**/*.rx2
    std::vector<std::vector<Locator>> package_locators;      // export_dlc.py's list per package
    std::vector<std::vector<Locator>> package_locators_deduped; // export_dlc_missions.py dedupe_locators
    std::set<std::string> shipped_streams;                   // lower case: world streams some archive holds
    // every locator by (district lower, name lower), in prepare_district.py's `locators` order (base, then each package)
    std::unordered_map<std::string, std::vector<const Locator*>> all_by_key;
    std::unordered_map<std::string, std::vector<const Locator*>> base_by_name;
    std::vector<std::unordered_map<std::string, std::vector<const Locator*>>> package_by_name;

    static std::string key(std::string_view district, std::string_view name) { return lower(district) + "\n" + lower(name); }
    // prepare_district.py locator_matrix: the first locator of that stream and name (case-insensitive)
    const Locator* first(std::string_view stream, std::string_view name) const {
        const auto it = all_by_key.find(key(stream, name));
        return it == all_by_key.end() || it->second.empty() ? nullptr : it->second.front();
    }
    const std::vector<const Locator*>& all(std::string_view stream, std::string_view name) const {
        static const std::vector<const Locator*> none;
        const auto it = all_by_key.find(key(stream, name));
        return it == all_by_key.end() ? none : it->second;
    }
};

std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
    skate3::io::ifstream in(path, std::ios::binary);
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void load_spatial(Model& model, const RetailCatalogOptions& options, unsigned workers, Spatial& s, std::vector<std::string>& warnings) {
    const auto content = options.game_data / "content";
    const auto take_warnings = [&](ArchiveScan& scan) {
        std::move(scan.warnings.begin(), scan.warnings.end(), std::back_inserter(warnings));
    };
    // ---- the base game: missions.big (every group: volumes, locations, splines), then the world streams (volumes)
    try {
        const assets::BigArchive missions(content / "missions.big");
        auto scan = scan_archive(missions, false, 1, workers);
        take_warnings(scan);
        s.base_triggers = std::move(scan.triggers);
        s.mission_locators = std::move(scan.locators);
        s.mission_splines = std::move(scan.splines);
        s.mission_scripts = std::move(scan.scripts);
    } catch (const std::exception& error) {
        warnings.push_back(std::string("missions.big: ") + error.what());
    }
    {
        // HOST limit: export.py indexes every cSim_*.xsf of every world*.big (minutes of decoding at game start for the three
        // districts). The base world streams keep their trigger volumes in cSim_Global.xsf (RECOVERED from the retail
        // archives: MegaPark 1, SkateSchool 6, MaloofMoneyCup 2), except two DownTown cell volumes that no challenge record or
        // script names; only the global cell is read.
        std::vector<std::filesystem::path> worlds;
        std::error_code ec;
        for (skate3::io::directory_iterator it(content, ec), end; !ec && it != end; it.increment(ec)) {
            const auto name = it->path().filename().string();
            const auto low = lower(name);
            if (!low.starts_with("world") || !low.ends_with(".big")) continue;
            worlds.push_back(content / name);
            if (low.starts_with("worlddist_")) s.shipped_streams.insert(low.substr(5, low.size() - 9));
        }
        std::sort(worlds.begin(), worlds.end(), [](const auto& a, const auto& b) { return lower(a.filename().string()) < lower(b.filename().string()); });
        std::vector<ArchiveScan> scans(worlds.size());
        parallel_for(worlds.size(), workers, [&](std::size_t i) {
            try {
                const assets::BigArchive big(worlds[i]);
                scans[i] = scan_archive(big, true, 0, 1);
            } catch (const std::exception& error) {
                scans[i].warnings.push_back(worlds[i].filename().string() + ": " + error.what());
            }
        });
        for (auto& scan : scans) {
            take_warnings(scan);
            std::move(scan.triggers.begin(), scan.triggers.end(), std::back_inserter(s.base_triggers));
        }
    }
    // ---- the global locators: content/global_locators/**/*.rx2, sorted by path; the district is the file's folder
    {
        std::vector<std::pair<std::vector<std::string>, std::filesystem::path>> files;
        const auto root = content / "global_locators";
        std::error_code ec;
        for (auto it = skate3::io::recursive_directory_iterator(root, ec); !ec && it != skate3::io::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code type;
            if (!it->is_regular_file(type) || lower(it->path().extension().string()) != ".rx2") continue;
            const auto plain = skate3::io::plain_path(it->path());
            std::vector<std::string> parts;
            for (const auto& part : plain.lexically_relative(skate3::io::plain_path(skate3::io::long_path(root)))) parts.push_back(lower(part.string()));
            files.emplace_back(std::move(parts), plain);
        }
        std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [parts, path] : files) {
            try {
                const auto bytes = read_file(path);
                auto found = rx2_locators(bytes, path.parent_path().filename().string());
                std::move(found.begin(), found.end(), std::back_inserter(s.base_locators));
            } catch (const std::exception& error) {
                warnings.push_back("global locators " + path.filename().string() + ": " + error.what());
            }
        }
    }
    // ---- the DLC packs: every stream directory's volumes (mission groups and the world streams' cells), the mission groups'
    // locations and splines, the packs' locators
    s.package_triggers.resize(model.packages.size());
    s.package_locators.resize(model.packages.size());
    s.package_locators_deduped.resize(model.packages.size());
    std::vector<ArchiveScan> scans(model.packages.size());
    parallel_for(model.packages.size(), workers, [&](std::size_t p) {
        auto& package = model.packages[p];
        try {
            package.archive = std::make_unique<assets::BigArchive>(package.big);
        } catch (const std::exception& error) {
            scans[p].warnings.push_back(package.big.filename().string() + ": " + error.what());
            return;
        }
        if (!package.has_database) return;
        scans[p] = scan_archive(*package.archive, false, 2, 1);
        // export_dlc.py: locators of data/content/global_locators/<group>/<stream>/* and the world streams' .loc tables
        std::vector<Locator> found;
        for (const auto& e : package.archive->entries()) {
            const auto parts = split(e.path, '/');
            const bool loc = e.path.ends_with(".loc");
            const bool global = e.path.starts_with("data/content/global_locators/") && parts.size() >= 6;
            const bool stream = e.path.starts_with("data/content/world/stream/") && loc && parts.size() >= 6;
            if (!global && !stream) continue;
            if (!loc && !e.path.ends_with(".rx2")) continue;
            try {
                const auto data = package.archive->read(e);
                auto records = loc ? parse_loc_xml({reinterpret_cast<const char*>(data.data()), data.size()}, std::string(parts[4]))
                                   : rx2_locators(data, std::string(parts[4]));
                std::move(records.begin(), records.end(), std::back_inserter(found));
            } catch (const std::exception& error) {
                scans[p].warnings.push_back(package.big.filename().string() + ":" + e.path + ": " + error.what());
            }
        }
        // the .rx2 copies first, then one copy per (stream, name, matrix rounded to 4 decimals)
        std::stable_sort(found.begin(), found.end(), [](const Locator& a, const Locator& b) { return a.rx2 && !b.rx2; });
        std::unordered_set<std::string> seen;
        for (auto& l : found)
            if (seen.insert(rounded_key(l)).second) s.package_locators[p].push_back(std::move(l));
        // export_dlc_missions.py dedupe_locators: copies whose matrices agree within 1e-4 (the .loc text rounds)
        for (const auto& l : s.package_locators[p]) {
            const bool same = std::any_of(s.package_locators_deduped[p].begin(), s.package_locators_deduped[p].end(), [&](const Locator& k) {
                if (lower(k.district) != lower(l.district) || lower(k.name) != lower(l.name)) return false;
                for (std::size_t i = 0; i < 16; ++i)
                    if (!(std::abs(k.matrix[i] - l.matrix[i]) <= 1e-4)) return false;
                return true;
            });
            if (!same) s.package_locators_deduped[p].push_back(l);
        }
    });
    for (std::size_t p = 0; p < model.packages.size(); ++p) {
        take_warnings(scans[p]);
        s.package_triggers[p] = std::move(scans[p].triggers);
        // RECOVERED (the packs' data/content/missions/<group>/cSim_Global.xsf hold the same 0x00EB0009 / 0x00EB0021 records as
        // missions.big): the Python export read mission arenas from content/missions.big only, so its bundle has no
        // mission-local start or spline for a DLC challenge; they are read here (deliberate difference, see the header).
        std::move(scans[p].locators.begin(), scans[p].locators.end(), std::back_inserter(s.mission_locators));
        std::move(scans[p].splines.begin(), scans[p].splines.end(), std::back_inserter(s.mission_splines));
        std::move(scans[p].scripts.begin(), scans[p].scripts.end(), std::back_inserter(s.mission_scripts));
        if (model.packages[p].archive)
            for (const auto& e : model.packages[p].archive->entries()) { // package.json "worlds"
                const auto parts = split(e.path, '/');
                if (e.path.starts_with("data/content/world/stream/") && parts.size() >= 6) s.shipped_streams.insert(lower(parts[4]));
            }
    }
    // ---- indexes
    s.group_triggers_package.resize(model.packages.size());
    for (const auto& t : s.base_triggers) {
        s.trigger_index[t.id] = &t;
        s.group_triggers_base[t.group].push_back(&t);
    }
    for (std::size_t p = 0; p < model.packages.size(); ++p)
        for (const auto& t : s.package_triggers[p]) {
            s.trigger_index[t.id] = &t; // the last copy of an id wins (a dict comprehension); the retail ids are unique
            s.group_triggers_package[p][t.group].push_back(&t);
        }
    for (const auto& l : s.mission_locators) s.mission_locators_by_group[l.group].push_back(&l);
    for (const auto& sp : s.mission_splines) s.mission_splines_by_key[{sp.group, sp.guid}] = &sp;
    s.package_by_name.resize(model.packages.size());
    for (const auto& l : s.base_locators) {
        s.all_by_key[Spatial::key(l.district, l.name)].push_back(&l);
        s.base_by_name[l.name].push_back(&l);
    }
    for (std::size_t p = 0; p < model.packages.size(); ++p) {
        for (const auto& l : s.package_locators[p]) s.all_by_key[Spatial::key(l.district, l.name)].push_back(&l);
        for (const auto& l : s.package_locators_deduped[p]) s.package_by_name[p][l.name].push_back(&l);
    }
}

// ---------------------------------------------------------------- strings

// The English string tables (export.py read_localization): data/fe/languages/english/* category chunks with the archive's
// histogram. Later tables override earlier ones (dict.update).
struct Strings {
    std::vector<std::shared_ptr<assets::AptLocalization>> tables;
    std::optional<std::string> get(std::string_view id) const {
        for (auto it = tables.rbegin(); it != tables.rend(); ++it)
            if (const auto s = (*it)->find(id)) return utf8(*s);
        return std::nullopt;
    }
    // `archives` in the export's order: the first histogram found serves every category chunk.
    void add(const std::vector<const assets::BigArchive*>& archives, bool histogram_by_underscores) {
        std::vector<std::uint8_t> histogram;
        std::vector<std::pair<const assets::BigArchive*, const assets::BigEntry*>> categories;
        for (const auto* big : archives)
            for (const auto& e : big->entries()) {
                const std::string p = lower(e.path);
                if (p.find("/languages/english/") == std::string::npos) continue;
                if (p.find(histogram_by_underscores ? "_histogram_" : "histogram") != std::string::npos) {
                    if (histogram.empty()) histogram = big->read(e);
                } else categories.emplace_back(big, &e);
            }
        if (histogram.empty()) return;
        for (const auto& [big, e] : categories) {
            const auto data = big->read(*e);
            if (data.size() < 4 || data[0] != 0 || data[1] != 0x90 || data[2] != 0x03 || data[3] != 0) continue;
            try {
                tables.push_back(std::make_shared<assets::AptLocalization>(assets::AptLocalization::parse(data, histogram)));
            } catch (const std::exception&) {
            }
        }
    }
};
struct Language {
    Strings base;
    std::vector<Strings> package;
    // export.py localize / the export's `localized`: the base strings (a DLC challenge: its package's first), else the id.
    std::string mission_text(const std::string& value, int scope) const {
        if (value.empty()) return value;
        if (scope >= 0)
            if (auto s = package[static_cast<std::size_t>(scope)].get(value)) return *s;
        if (auto s = base.get(value)) return *s;
        return value;
    }
    // prepare_district.py `language`: the base strings, then each package's (setdefault).
    std::optional<std::string> any(const std::string& value) const {
        if (auto s = base.get(value)) return s;
        for (const auto& p : package)
            if (auto s = p.get(value)) return s;
        return std::nullopt;
    }
    // prepare_district.py localized(): only ID_ strings are looked up; an unresolved one stays as written (and is reported).
    std::string localized(const std::string& value, std::vector<std::string>* unresolved = nullptr) const {
        if (!value.starts_with("ID_")) return value;
        if (auto s = any(value)) return *s;
        if (unresolved) unresolved->push_back("Unresolved map location text: " + value);
        return value;
    }
};

// ---------------------------------------------------------------- 3. the challenges

std::array<float, 16> to_floats(const Matrix& m) {
    std::array<float, 16> out{};
    for (std::size_t i = 0; i < 16; ++i) out[i] = static_cast<float>(m[i]);
    return out;
}
// ==== career story ==== where a player sent to a locator stands: its position slot 0, or the locator itself without slots
// (RECOVERED cLocationManager::GetSpawnLocation 82910EB0; the user's TU3 session tu3-20261217-132309 stands on slot 0 of
// photo_univ_05_challengelocator_01, 4 m from the locator, which marks the sign-up character).
std::array<float, 16> arrival(const Locator& l) { return l.slots.empty() ? to_floats(l.matrix) : l.slots.front(); }
// The first-stage facts of a `challenges` row (export.py derive: the mission index row).
struct MissionRow {
    int row = -1, scope = -1;
    int global_row = -1, world_row = -1;
    std::string id, template_name, world, world_stream, locator;
    std::vector<const Locator*> location_matches;
    bool unreachable = false;
};

struct Builder {
    const Model& model;
    const Spatial& spatial;
    const Language& language;
    std::vector<std::string>& warnings;
    const Keys& k = keys();
    std::unordered_map<std::uint64_t, std::vector<int>> outgoing_cache;
    std::unordered_map<std::uint64_t, int> ribbon_indicators, ribbon_splines; // base rows by key (the last copy)
    // prepare_district.py world_rows: the first `world` row of each key over the base rows and every package's
    std::unordered_map<std::uint64_t, int> world_rows;

    void warn(std::string text) { warnings.push_back(std::move(text)); }

    // prepare_district.py world_field: the world row's own field, else its parent's (the first `world` row of the parent key).
    Model::Field world_field(int row, std::uint64_t key) const {
        std::unordered_set<std::uint64_t> seen;
        while (row >= 0 && seen.insert(model.col(row).key).second) {
            if (const auto f = model.own(row, key)) return f;
            const auto parent = world_rows.find(model.col(row).parent);
            row = parent == world_rows.end() ? -1 : parent->second;
        }
        return {};
    }
    std::string world_text(int row, std::uint64_t key) const { return text_of(world_field(row, key)); }
    missions::MapCategory map_category(const Model::Field& f, int scope) const {
        if (!f || f.value->array) return {};
        const int row = model.target(k.c_map_category, ref_key(*f.value, f.value->raw), f.owner, {}, scope);
        return {static_cast<int>(number_of(model.field(row, Keys::category_order, scope)).value), text_of(model.field(row, Keys::category_title, scope))};
    }

    MissionRow index_row(int row, int scope) {
        MissionRow out;
        out.row = row;
        out.scope = scope;
        const auto& c = model.col(row);
        out.id = model.row_name(row);
        out.template_name = model.name(c.parent, row);
        if (const auto g = model.field(row, k.global_data, scope); g && !g.value->array) {
            if (const auto ref = typed_ref(*g.value, g.value->raw)) out.global_row = model.target(ref->cls, ref->key, row, {}, scope);
        }
        if (out.global_row >= 0) {
            out.locator = location_name(model.field(out.global_row, k.location, scope));
            if (const auto w = model.field(out.global_row, k.world, scope); w && !w.value->array && w.value->raw.size() >= 8)
                out.world_row = model.target(k.c_world, ref_key(*w.value, w.value->raw), out.global_row, {}, scope);
        }
        if (out.world_row >= 0) {
            out.world = model.row_name(out.world_row);
            out.world_stream = text_of(model.field(out.world_row, k.world_stream, scope));
        }
        // the start locator: every global locator of that name (the base game's; a DLC challenge: its package's too)
        if (const auto it = spatial.base_by_name.find(out.locator); it != spatial.base_by_name.end()) out.location_matches = it->second;
        if (scope >= 0) {
            const auto& by_name = spatial.package_by_name[static_cast<std::size_t>(scope)];
            if (const auto it = by_name.find(out.locator); it != by_name.end())
                out.location_matches.insert(out.location_matches.end(), it->second.begin(), it->second.end());
        }
        if (out.world_stream.empty()) {
            // export.py:719: some world collections carry no WorldStream; a unique district of the locator match stands in
            std::set<std::string> districts;
            for (const auto* l : out.location_matches)
                if (!l->district.empty()) districts.insert(l->district);
            if (districts.size() == 1) out.world_stream = *districts.begin();
        }
        if (!out.world_stream.empty()) {
            std::vector<const Locator*> scoped;
            const std::string stream = lower(out.world_stream);
            for (const auto* l : out.location_matches)
                if (lower(l->district) == stream) scoped.push_back(l);
            if (!scoped.empty()) out.location_matches = std::move(scoped);
        }
        return out;
    }

    // export.py derive: the references a row's own fields hold to objective / group / failure-objective records, in field,
    // element and byte order (typed references, else any embedded {class, key} pair at a 4-byte step).
    const std::vector<int>& outgoing(int row, int scope) {
        const std::uint64_t cache_key = (std::uint64_t(static_cast<std::uint32_t>(row)) << 8) | std::uint64_t(scope + 1);
        if (const auto it = outgoing_cache.find(cache_key); it != outgoing_cache.end()) return it->second;
        std::vector<int> out;
        const auto relevant = [&](std::uint64_t cls) { return cls == k.c_objective || cls == k.c_group || cls == k.c_failure; };
        for (const auto* v : Model::own_fields(model.col(row))) {
            if (v->type == k.t_text) continue;
            for (const auto raw : items_of(*v)) {
                if (const auto ref = typed_ref(*v, raw)) {
                    if (ref->key && relevant(ref->cls))
                        if (const int t = model.target(ref->cls, ref->key, row, ref->vault, scope); t >= 0) out.push_back(t);
                    continue;
                }
                for (std::size_t offset = 0; offset + 16 <= raw.size(); offset += 4) {
                    const auto cls = be64(raw, offset), key = be64(raw, offset + 8);
                    if (!key || !relevant(cls)) continue;
                    if (const int t = model.target(cls, key, row, {}, scope); t >= 0) out.push_back(t);
                }
            }
        }
        return outgoing_cache.emplace(cache_key, std::move(out)).first->second;
    }
    // export.py:735: the objective, group and failure-objective records reachable from the global data, breadth first.
    std::vector<int> objective_records(int global_row, int scope) {
        std::vector<int> relevant, queue;
        std::unordered_set<int> seen, listed;
        if (global_row >= 0) queue.push_back(global_row);
        for (std::size_t head = 0; head < queue.size(); ++head) {
            const int node = queue[head];
            if (!seen.insert(node).second) continue;
            for (const int owner : model.chain(node, scope))
                for (const int dest : outgoing(owner, scope))
                    if (!seen.contains(dest)) {
                        if (listed.insert(dest).second) relevant.push_back(dest);
                        queue.push_back(dest);
                    }
        }
        return relevant;
    }

    // tChallengePresentationEvent {type, arg1, arg2, word}: the two arguments are offsets into the vault's string pool, 16 = none
    // (prepare_district.py:411 bank_string).
    std::vector<missions::PresentationEvent> events(const Model::Field& f) {
        std::vector<missions::PresentationEvent> out;
        if (!f || !f.value->array) return out;
        const auto pool = [&](std::uint32_t word) -> std::string {
            if (word == 16) return {};
            const Bytes heap = f.value->heap;
            if (word < heap.size()) {
                const auto* begin = heap.data() + word;
                const auto* end = std::find(begin, heap.data() + heap.size(), std::uint8_t{0});
                if (end != heap.data() + heap.size() && end > begin) return std::string(reinterpret_cast<const char*>(begin), static_cast<std::size_t>(end - begin));
            }
            return "#" + std::to_string(word);
        };
        for (const auto raw : f.value->array->items) {
            missions::PresentationEvent e;
            if (raw.size() >= 12 && raw.size() % 4 == 0) {
                e.type = be32(raw, 0);
                e.arg1 = pool(be32(raw, 4));
                e.arg2 = pool(be32(raw, 8));
            }
            out.push_back(std::move(e));
        }
        return out;
    }
    // tObjectiveDefinition / tCompiledLua: the Lua source at the first pointer.
    static std::string lua_source(const AttribValue& v, Bytes raw) {
        if (raw.size() < 12) return {};
        return heap_string(v.heap, be32(raw, 0));
    }
    std::string objective_source(const Model::Field& f) const {
        if (!f || f.value->array || (f.value->type != k.t_objective_def && f.value->type != k.t_compiled)) return {};
        return lua_source(*f.value, f.value->raw);
    }

    std::optional<missions::Mission> build(const MissionRow& info);
};

// prepare_district.py:402: `<group>_challengelocator_<digits>` (case-insensitive, the shortest group).
std::optional<std::string> asset_group_of(const std::string& location) {
    const std::string low = lower(location);
    static constexpr std::string_view marker = "_challengelocator_";
    for (std::size_t at = low.find(marker, 1); at != std::string::npos; at = low.find(marker, at + 1)) {
        const std::string_view digits = std::string_view(low).substr(at + marker.size());
        if (!digits.empty() && std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) return low.substr(0, at);
    }
    return std::nullopt;
}

std::optional<missions::Mission> Builder::build(const MissionRow& info) {
    const int scope = info.scope;
    missions::Mission m;
    m.id = info.id;
    m.family = info.template_name;
    m.district = info.world_stream;
    m.world = info.world;
    const int g = info.global_row;
    {
        const auto title = model.field(g, k.title, scope), description = model.field(g, k.description, scope);
        m.title = is_text(title) ? language.mission_text(text_of(title), scope) : std::string();
        m.description = is_text(description) ? language.mission_text(text_of(description), scope) : std::string();
    }
    // ---- the records: local data (the first challenge_local_data reference of the challenge's fields), objectives
    int local = -1;
    for (const auto& f : model.all_fields(info.row, scope)) {
        if (f.value->array) continue;
        const auto ref = typed_ref(*f.value, f.value->raw);
        if (!ref || ref->cls != k.c_local) continue;
        local = model.target(ref->cls, ref->key, info.row, ref->vault, scope);
        if (local >= 0) break;
    }
    const auto local_field = [&](std::uint64_t key) { return model.field(local, key, scope); };
    // The export's reference policy (same vault, then the main banks) against the reference as the game's database resolves it
    // (ChallengeDb::follow: the vault a tVaultedRefSpec names). They agree on the retail data; a disagreement is reported.
    {
        const auto check = [&](std::uint64_t key, int resolved, const char* what) {
            const auto f = model.field(info.row, key, scope);
            if (!f || f.value->array) return;
            const assets::ChallengeDb::Ref from{model.rows[static_cast<std::size_t>(f.owner)].db, &model.col(f.owner), model.vault_of(f.owner)};
            const auto followed = model.cdb->follow(from, f.value->raw, f.value->heap);
            const auto* mine = resolved >= 0 ? &model.col(resolved) : nullptr;
            if (followed.collection == mine) return;
            const auto ref = typed_ref(*f.value, f.value->raw);
            warn(m.id + ": the " + what + " reference (vault \"" + (ref ? ref->vault : std::string()) + "\") is " +
                 (followed ? "in " + followed.vault : std::string("in no vault ChallengeDb::follow reaches (the named vault is not shipped)")) + "; the export's policy takes " +
                 (resolved >= 0 ? model.vault_of(resolved) : std::string("none")));
        };
        check(k.global_data, g, "GlobalData");
        check(Keys::local_data, local, "local data");
    }
    const std::vector<int> records = objective_records(g, scope);
    std::vector<int> objectives;
    for (const int r : records)
        if (model.col(r).class_key == k.c_objective) objectives.push_back(r);
    // ==== career story ==== (user play 2026-11-15: Movin' On Up showed no dumpster outline / arrows) a challenge whose
    // missions.big group is not named like it (film_univ_09 -> tut_univ_01, film_skpk_univ_01 -> tut_skpk_univ_01, the
    // tut_skpk_* and hom_*_sp records): its volumes, locators and indicator splines are in its ASSET GROUP, the group of its
    // Location locator (RECOVERED from the data, session notes mission-pres-report.md). The id is tried first, as before.
    // ==== career story ==== a challenge whose id begins with a digit keeps its missions.big group under `_<id>` (the 1-Ups:
    // `_1up_univ_01`, its locators `_1up_univ_01_startlocator_round_1`): without this none of them had a volume, a locator
    // or a start slot.
    const std::string own_group = [&] {
        const std::string id = lower(m.id), under = "_" + id;
        const auto& groups = scope >= 0 ? spatial.group_triggers_package[static_cast<std::size_t>(scope)] : spatial.group_triggers_base;
        const bool plain = groups.contains(id) || spatial.mission_locators_by_group.contains(id);
        const bool underscored = groups.contains(under) || spatial.mission_locators_by_group.contains(under);
        return !plain && underscored ? under : id;
    }();
    // ---- challenge hulls (session notes challenge-props-design.md): the groups the challenge needs loaded
    if (const auto hulls = model.field(g, 0x876BF0819AA58858ull, scope); hulls && hulls.value->array)
        for (const auto raw : hulls.value->array->items) {
            if (raw.size() < 4) continue;
            auto name = lower(heap_string(hulls.value->heap, be32(raw, 0)));
            if (!name.empty()) m.required_hulls.push_back(std::move(name));
        }
    std::string asset_group = asset_group_of(location_name(model.field(g, k.location, scope))).value_or(own_group);
    // ==== contests ==== street_dwtn_01's group is spelled `street_dtwn_01` in the game's data; only its required hull names it (RECOVERED)
    const auto in_data = [&](const std::string& group) {
        return (scope >= 0 ? spatial.group_triggers_package[static_cast<std::size_t>(scope)] : spatial.group_triggers_base).contains(group) || spatial.mission_locators_by_group.contains(group);
    };
    if (!in_data(own_group) && !in_data(asset_group))
        if (const auto hull = std::find_if(m.required_hulls.begin(), m.required_hulls.end(), in_data); hull != m.required_hulls.end()) m.asset_group = asset_group = *hull;
    // the challenge's own trigger volumes: the volumes of the mission group named like the challenge
    std::vector<const Trigger*> volumes;
    {
        const auto& groups = scope >= 0 ? spatial.group_triggers_package[static_cast<std::size_t>(scope)] : spatial.group_triggers_base;
        if (const auto it = groups.find(own_group); it != groups.end()) volumes = it->second;
        else if (const auto it2 = groups.find(asset_group); asset_group != own_group && it2 != groups.end()) volumes = it2->second;
        // ==== career story ==== an `_ol` record has no group of its own: its volumes are in its twin's group (RECOVERED from the
        // data: race_dwtn_03's group holds `race_dwtn_03_racegate_FINISH_ol`; race_dwtn_03_ol is the career's race and had no
        // volume at all, so its gates and finish could never be crossed).
        else if (const auto id = lower(m.id); id.ends_with("_ol"))
            if (const auto twin = groups.find(id.substr(0, id.size() - 3)); twin != groups.end()) volumes = twin->second;
    }
    const std::vector<const Trigger*> own_volumes = volumes;

    // ---- FTL and timing fields of the local data (prepare_district.py:125-142)
    double follow_distance = -1.0;
    if (const auto n = number_of(local_field(k.ftl_distance)); n.is_number() && n.value > 0) follow_distance = n.value;
    if (follow_distance > 0) m.follow_max_distance_meters = static_cast<float>(follow_distance);
    const auto timing = [&](std::string_view name) -> std::optional<float> {
        const auto n = number_of(local_field(attrib_hash64(name)));
        if (!n.is_number() || n.value < 0) return std::nullopt;
        return static_cast<float>(n.value);
    };
    m.countdown_delay_seconds = timing("CountdownDelay");
    m.team_introduction_delay_seconds = timing("TeamIntroductionDelay");
    m.out_of_bounds_seconds = timing("OutOfBoundsTime");
    m.replay_wait_seconds = timing("TimeToWaitBeforeReplay");
    const auto flag = [&](std::string_view name) { return number_of(local_field(attrib_hash64(name))).is_true(); };
    m.spawn_offboard = flag("SpawnOffboard");
    m.reset_ai_lines_on_bail = flag("ResetAILinesOnBail");
    m.reset_ai_lines_on_session_marker = flag("ResetAILinesOnPlayerUseSessionMarker");
    m.reset_objectives_on_session_marker = flag("ResetObjectivesOnPlayerUseSessionMarker");
    m.reset_objectives_on_wipeout = number_of(local_field(Keys::reset_on_wipeout)).is_true();
    if (const auto f = local_field(Keys::unique_trick_group); f && !f.value->array)
        if (const auto ref = typed_ref(*f.value, f.value->raw); ref && ref->key)
            if (const int r = model.target(ref->cls, ref->key, f.owner, ref->vault, scope); r >= 0) m.unique_trick_group = model.row_name(r);
    const auto local_text = [&](std::string_view name) { return text_of(local_field(attrib_hash64(name))); };
    m.central_complete = local_text("CentralMessageHALIDChallengeComplete");
    m.central_failed = local_text("CentralMessageHALIDChallengeFailed");
    m.central_return_to_area = local_text("CentralMessageHALIDReturnToChallengeArea");
    m.central_team_indication = local_text("CentralMessageHALIDTeamIndication");
    m.audio_player_restart = local_text("AudioPlayerRestartChallenge");
    m.audio_player_failed = local_text("AudioPlayerFailedChallenge");
    m.audio_player_quit = local_text("AudioPlayerQuitChallenge");
    m.audio_player_succeed = local_text("AudioPlayerSucceedChallenge");
    m.audio_player_won = local_text("AudioPlayerWonChallenge");

    // ---- the mission-local start (prepare_district.py:143-168): the StartLocation locator of the challenge's own arena
    const std::vector<const MissionLocator*>* group_locators = nullptr;
    if (const auto it = spatial.mission_locators_by_group.find(own_group); it != spatial.mission_locators_by_group.end()) group_locators = &it->second;
    else if (const auto it2 = spatial.mission_locators_by_group.find(asset_group); it2 != spatial.mission_locators_by_group.end()) group_locators = &it2->second;
    const auto start_field = local_field(k.start_location);
    const bool has_start_name = start_field && !start_field.value->array && start_field.value->type == k.t_location && start_field.value->raw.size() >= 4;
    const std::string start_name = location_name(start_field);
    {
        std::vector<const MissionLocator*> variants; // records that differ in matrix or slots
        if (has_start_name && group_locators)
            for (const auto* l : *group_locators) {
                if (l->name != start_name) continue;
                if (std::none_of(variants.begin(), variants.end(), [&](const MissionLocator* v) { return v->matrix == l->matrix && v->slots == l->slots; }))
                    variants.push_back(l);
            }
        if (variants.size() == 1) {
            const auto& l = *variants.front();
            m.challenge_start = l.slots.empty() ? l.matrix : l.slots[0]; // AI.RepositionAI(0, StartLocation, 0): see arrival()
            if (follow_distance > 0 && l.slots.size() > 1) m.leader_start = l.slots[1];
            m.start_slots.assign(l.slots.begin(), l.slots.end()); // ==== career story ==== every position slot (AI.RepositionAI(id, StartLocation, slot ...))
        } else if (follow_distance > 0 && !start_name.empty()) warn(m.id + ": Missing or ambiguous mission-local start " + start_name);
    }
    // ---- spline VisualIndicators (prepare_district.py:169-245): kind 0 = a ribbon_indicator at a locator of the challenge's
    // arena (its ribbon_spline GUID); kind 1 = an EB0021 spline of the arena, world space
    struct Indicator {
        std::uint32_t kind{};
        std::uint64_t guid{};
        std::string locator;
        std::uint64_t ribbon{}, colour{}; // ==== career story ==== the ribbon_indicator and ribbon_spline_colour keys (kind 0)
        bool valid = false;
    };
    const auto indicators_in = [&](const AttribValue* value) { // a VisualIndicators field (an objective's, a contest round's)
        std::vector<Indicator> out;
        struct { const AttribValue* value; } f{value};
        if (!f.value || !f.value->array) return out;
        for (const auto raw : f.value->array->items) {
            Indicator ind;
            if (raw.size() != 80) {
                out.push_back(ind);
                continue;
            }
            ind.kind = be32(raw, 0);
            if (ind.kind == 1) {
                ind.guid = be64(raw, 16);
                ind.valid = true;
            } else if (ind.kind == 0 && be64(raw, 32) == k.c_ribbon_indicator) {
                ind.locator = heap_string(f.value->heap, be32(raw, 24)); // TU3 AddVisualIndicator 82D4F7C4: +0x18 is the location record
                ind.ribbon = be64(raw, 40);
                ind.colour = be64(raw, 64);
                if (!ind.locator.empty()) {
                    // ribbon_indicator -> its ribbon_spline reference -> the spline's GUID (base records, own fields)
                    if (const auto ri = ribbon_indicators.find(be64(raw, 40)); ri != ribbon_indicators.end())
                        if (const auto ref = model.own(ri->second, Keys::ribbon_spline_ref); ref && !ref.value->array && ref.value->raw.size() >= 24)
                            if (const auto rs = ribbon_splines.find(be64(ref.value->raw, 8)); rs != ribbon_splines.end()) {
                                const auto guid = number_of(model.own(rs->second, Keys::ribbon_guid));
                                if (guid.is_int() && guid.bits != 0) {
                                    ind.guid = guid.bits;
                                    ind.valid = true;
                                }
                            }
                }
            }
            out.push_back(std::move(ind));
        }
        return out;
    };
    const auto indicators = [&](int record) {
        // VisualIndicatorMode 1 (the dominations' goals): only the graph puts them up (SetObjectiveStatus 82C73FC8)
        if (const auto mode = model.field(record, 0x16F350C53880EAA9ull, scope); mode && !mode.value->array && mode.value->as_int32() == 1) return std::vector<Indicator>{};
        const auto f = model.field(record, k.visual_indicators, scope);
        return indicators_in(f ? f.value : nullptr);
    };
    if (follow_distance > 0) {
        std::vector<missions::Mission::EndpointIndicator> endpoints;
        for (const int r : records)
            for (const auto& ind : indicators(r)) {
                if (!ind.valid || ind.kind != 0 || !group_locators) continue;
                for (const auto* l : *group_locators)
                    if (l->name == ind.locator && std::none_of(endpoints.begin(), endpoints.end(), [&](const auto& e) { return e.spline_guid == ind.guid && e.transform == l->matrix; }))
                        endpoints.push_back({ind.guid, l->matrix, ind.ribbon, ind.colour});
            }
        if (endpoints.size() == 1) m.endpoint_indicator = endpoints[0];
        else if (endpoints.size() > 1) warn(m.id + ": Ambiguous endpoint indicator");
    }
    // ---- sign-up camera (prepare_district.py:194)
    {
        const auto vec3 = [&](std::uint64_t key) -> std::optional<std::array<float, 3>> {
            const auto f = model.field(g, key, scope);
            if (!f || f.value->array || f.value->raw.size() < 12 || (f.value->type != k.t_vector3)) return std::nullopt;
            std::array<float, 3> out{bef(f.value->raw, 0), bef(f.value->raw, 4), bef(f.value->raw, 8)};
            if (!std::isfinite(out[0]) || !std::isfinite(out[1]) || !std::isfinite(out[2])) return std::nullopt;
            return out;
        };
        const bool enabled = number_of(model.field(g, Keys::camera_enabled, scope)).is_true();
        const auto location = vec3(Keys::camera_location), direction = vec3(Keys::camera_direction);
        const auto fov = number_of(model.field(g, Keys::camera_fov, scope));
        if (enabled && location && direction && fov.is_number() && fov.value > 0 && fov.value < 180)
            m.signup_camera = missions::Mission::SignupCamera{*location, *direction, static_cast<float>(fov.value)};
    }
    // ---- OTSTriggerBoundary: the spot's own trigger volume (the same reference shape as FTLEndVolume)
    {
        auto f = local_field(attrib_hash64("OTSTriggerBoundary"));
        if (!f) f = model.field(g, attrib_hash64("OTSTriggerBoundary"), scope);
        if (f && !f.value->array && f.value->raw.size() >= 16) {
            const auto id = be64(f.value->raw, f.value->raw.size() - 8);
            if (id && std::any_of(own_volumes.begin(), own_volumes.end(), [&](const Trigger* t) { return t->id == id; })) m.spot_trigger_volume_id = id;
        }
    }
    // ---- FTLEndVolume: the last 8 bytes of the reference are the trigger volume's id (prepare_district.py:201)
    {
        const auto f = local_field(k.ftl_end_volume);
        std::uint64_t end_id = 0;
        if (f && !f.value->array && f.value->raw.size() >= 16) end_id = be64(f.value->raw, f.value->raw.size() - 8);
        const auto matching = end_id ? std::count_if(own_volumes.begin(), own_volumes.end(), [&](const Trigger* t) { return t->id == end_id; }) : 0;
        if (follow_distance > 0 && matching == 1) m.follow_end_volume_id = end_id;
        else if (follow_distance > 0) warn(m.id + ": FTLEndVolume reference did not resolve to exactly one trigger volume");
    }
    // ---- every objective's spline indicators (S3MIS016), then every contest round's
    // ==== career story ==== (user play 2026-11-15: the Maloof jam's lines "aren't counting") a contest round scores only
    // inside its SpotVolumes and shows where they are with its own VisualIndicators (contest_shared setup_round:
    // VisualIndicators.AddIndicator(group, CurRound.VisualIndicators[i])): the same tVisualIndicator records as an
    // objective's. A round's indicators carry `objective` = kRoundIndicator + the round's number (1-based).
    // Where: in any arena the challenge has loaded (tut_sksc_11's stand in its second hull's, five Hall of Meats' in the asset group's), else in the
    // world; one in another challenge's arena is not there (TU3: cLocationManager::GetLocationInfo finds nothing, 82D4F328).
    std::vector<std::string> loaded{own_group, asset_group};
    loaded.insert(loaded.end(), m.required_hulls.begin(), m.required_hulls.end());
    loaded.push_back(lower(info.world_stream));
    const auto marker_place = [&](const std::string& name) -> std::optional<std::array<float, 16>> {
        for (const auto& group : loaded)
            if (const auto at = spatial.mission_locators_by_group.find(group); at != spatial.mission_locators_by_group.end())
                for (const auto* l : at->second)
                    if (l->name == name) return l->matrix;
        const auto* l = spatial.first(info.world_stream, name);
        if (!l) return std::nullopt;
        std::array<float, 16> out{};
        for (std::size_t i = 0; i < 16; ++i) out[i] = static_cast<float>(l->matrix[i]);
        return out;
    };
    std::vector<std::pair<std::vector<Indicator>, std::uint32_t>> indicator_lists;
    for (std::size_t index = 0; index < objectives.size(); ++index) indicator_lists.push_back({indicators(objectives[index]), static_cast<std::uint32_t>(index)});
    // (the records an array field lists, followed as the game's database does it, as the run-time bridge reads them)
    const auto listed = [&](const char* name) {
        const auto f = local_field(attrib_hash64(name));
        if (!f || !f.value->array) return std::vector<assets::ChallengeDb::Ref>{};
        return model.cdb->follow_all({model.rows[static_cast<std::size_t>(f.owner)].db, &model.col(f.owner), model.vault_of(f.owner)}, *f.value);
    };
    {
        std::uint32_t number = 0;
        for (const auto& record : listed("ContestRounds")) {
            ++number;
            if (!record) { warn(m.id + ": contest round " + std::to_string(number) + " record not found; its indicators are not shown"); continue; }
            indicator_lists.push_back({indicators_in(model.cdb->field(record, k.visual_indicators)), missions::Mission::kRoundIndicator + number});
            if (const auto* crowds = model.cdb->field(record, "LargeCrowdData"); crowds && crowds->array && !crowds->array->items.empty())
                if (const auto people = local_field(0xDCC1CC2CEFBD33BEull)) m.crowd_people = ref_key(*people.value, people.value->raw); // 82D5B258
        }
    }
    // ==== career story ==== the cutscenes with characters: the introduction's presentation events (type 5: a pro's own challenge) and
    // the winner's celebration, a contest's OutroNIS or, for a race, its heat's NISOutroDefinition (race_shared/outro_nis)
    {
        const auto add = [&](const std::string& scene) {
            if (!scene.empty() && std::find(m.scenes.begin(), m.scenes.end(), scene) == m.scenes.end()) m.scenes.push_back(scene);
        };
        const auto named = [](const AttribValue* v) { return v && !v->array && v->raw.size() >= 4 ? heap_string(v->heap, be32(v->raw, 0)) : std::string(); };
        for (const auto& event : events(local_field(attrib_hash64("IntroPresentationEvents")))) if (event.type == 5) add(event.arg1);
        const auto heats = listed("RaceHeats");
        for (const auto& heat : heats) if (heat) add(named(model.cdb->field(heat, "NISOutroDefinition")));
        if (const auto outro = local_field(attrib_hash64("OutroNIS")); outro && heats.empty()) add(named(outro.value));
        for (const auto& event : events(model.field(g, 0x96A46E5F831631C6ull, scope))) if (event.type == 5) m.signup_scenes.push_back(event.arg1);
    }
    // ==== career story ==== the challenge's own VisualIndicators (a race's chevrons along its line: race_shared setup_heat adds
    // self.VisualIndicators[i] to its group, the graph's `self` field being the local data's, else the global data's)
    {
        auto own = local_field(k.visual_indicators);
        if (!own || !own.value->array) own = model.field(g, k.visual_indicators, scope);
        if (own && own.value->array) indicator_lists.push_back({indicators_in(own.value), missions::Mission::kChallengeIndicator});
    }
    for (const auto& [indicator_list, indicator_tag] : indicator_lists)
        for (const auto& ind : indicator_list) {
            if (!ind.valid) continue;
            missions::Mission::SplineIndicator out;
            out.objective = indicator_tag;
            out.source = ind.kind;
            out.spline_guid = ind.guid;
            out.ribbon_indicator = ind.ribbon;
            out.ribbon_colour = ind.colour;
            if (ind.kind == 1) {
                const MissionSpline* line = nullptr;
                for (const auto& group : loaded)
                    if (const auto it = spatial.mission_splines_by_key.find({group, ind.guid}); !line && it != spatial.mission_splines_by_key.end()) line = it->second;
                if (!line || line->segments.empty()) {
                    if (ind.guid) warn(m.id + ": Kind-1 indicator spline " + hex16(ind.guid) + " is not in the challenge's arenas");
                    continue;
                }
                out.transform = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
                for (const auto& segment : line->segments) {
                    std::array<std::array<float, 4>, 4> s{};
                    for (std::size_t i = 0; i < 16; ++i) s[i / 4][i % 4] = segment[i];
                    out.segments.push_back(s);
                }
                m.spline_indicators.push_back(std::move(out));
            } else if (const auto at = marker_place(ind.locator)) {
                out.transform = *at;
                m.spline_indicators.push_back(std::move(out));
            } else warn(m.id + ": indicator locator " + ind.locator + " is not in the challenge's arenas");
        }
    // ---- type, map tags, sign-up extent, Own the Spot requirements
    if (const auto f = model.field(g, k.challenge_type, scope); f && !f.value->array && f.value->raw.size() >= 4) m.challenge_type = be32(f.value->raw, 0);
    m.lists_objectives = number_of(model.field(g, 0x4C807B9C7F6C6F47ull, scope)).is_true();
    m.called_out = number_of(model.field(g, 0xC1FC992A38DB8136ull, scope)).is_true();
    const auto spoken = [&](std::uint64_t key) { // a tSpeechInfo: the character, then the line's number in 16 bits
        const auto f = model.field(g, key, scope);
        if (!f || f.value->array || f.value->raw.size() < 8) return missions::Mission::SpokenLine{};
        return missions::Mission::SpokenLine{static_cast<int>(be32(f.value->raw, 0)), static_cast<int>(be32(f.value->raw, 4) >> 16)};
    };
    m.poster_line = spoken(0xC1DAC73C643641E5ull);
    m.accept_line = spoken(0xA395EE23289D5D92ull);
    m.decline_line = spoken(0x7FDD51505C384C8Eull);
    if (const auto f = model.field(g, k.map_tags, scope); f && f.value->array)
        for (const auto raw : f.value->array->items) m.map_tags.push_back(raw.size() >= 4 ? heap_string(f.value->heap, be32(raw, 0)) : std::string());
    m.map_category = map_category(model.field(g, Keys::map_category, scope), scope);
    m.team_challenge = number_of(model.field(g, k.teams, scope)).is_true();
    m.debug_only = number_of(model.field(g, k.debug_only, scope)).is_true();
    if (const auto f = model.field(g, 0xE616ACDF5A36BFACull, scope); f && !f.value->array && f.value->raw.size() >= 16)
        if (const int icon = model.target(k.c_map_icons, be64(f.value->raw, 8), f.owner, {}, scope); icon >= 0) m.map_icon = model.row_name(icon);
    m.skaters_on_map = number_of(model.field(g, 0xB7D4C1528E49806Dull, scope)).is_true(); // 8284A248
    m.map_marks = static_cast<int>(number_of(local_field(attrib_hash64("MaxMiniMapIcons"))).value);
    m.teammate = static_cast<int>(number_of(model.field(g, 0x0AF3F024F18EAB9Dull, scope)).value); // 8255B238
    m.editor_exit = location_name(local_field(0x2995EDD8B9A656CCull));
    m.editor_takes_props = number_of(local_field(0x17D8F0E3E507C280ull)).is_true();
    m.object_dropper = number_of(model.field(g, attrib_hash64("EnableObjectDropper"), scope)).is_true();
    if (const auto f = local_field(0x2837E2DD59106C10ull); f && !f.value->array && f.value->raw.size() >= 4) m.card_states = be32(f.value->raw, 0); // ObjectiveStatusShownOnHUD
    if (const auto f = local_field(0x291D6D1B65AEFFD2ull); f && !f.value->array && f.value->raw.size() >= 4) m.card_news = be32(f.value->raw, 0); // ObjectiveNotificationShownOnHUD
    if (const auto f = local_field(0xE82A28BE11734CFAull)) m.card_live_beside_news = number_of(f).is_true();
    if (const auto f = local_field(0x52FC1A3F4D7EF1D8ull); f && !f.value->array) m.photo_effects = ref_key(*f.value, f.value->raw); // 82617FE8
    {
        // 82D54110..44 fetches this field for GenerateLocationActivityBBox; 82BD2884..94 uses 40 when it is not positive
        const auto signup = number_of(model.field(g, Keys::signup_extent, scope));
        if (!signup.is_number()) {
            warn(m.id + ": Missing authored signup extent; the challenge is left out");
            return std::nullopt;
        }
        m.signup_half_extent = signup.value > 0 ? static_cast<float>(signup.value) : 40.0f;
    }
    if (m.challenge_type == 9) { // Own the Spot
        const auto own = number_of(local_field(k.point_requirement)), kill = number_of(local_field(k.killed_it_score));
        if (!own.is_number() || !kill.is_number() || own.value < 0 || kill.value < 0) {
            warn(m.id + ": Invalid authored spot requirements; the challenge is left out");
            return std::nullopt;
        }
        m.spot = missions::Mission::SpotRequirements{static_cast<float>(own.value), static_cast<float>(kill.value)};
    }
    // ---- trigger volumes the scripts name by GUID but the challenge's own arena does not hold (S3MIS020)
    {
        std::set<std::uint64_t> script_ids;
        for (const int r : records) {
            const std::string source = objective_source(model.field(r, Keys::objective_def, scope)) + objective_source(model.field(r, Keys::points_valid, scope));
            for (std::size_t at = 0; at < source.size(); ++at) {
                if (source[at] != '"' && source[at] != '\'') continue;
                std::size_t end = at + 1;
                while (end < source.size() && source[end] >= '0' && source[end] <= '9') ++end;
                const std::size_t digits = end - at - 1;
                if (digits < 16 || digits > 20 || end >= source.size() || (source[end] != '"' && source[end] != '\'')) continue;
                std::uint64_t value = 0;
                const auto parsed = std::from_chars(source.data() + at + 1, source.data() + end, value);
                if (parsed.ec == std::errc{} && parsed.ptr == source.data() + end) script_ids.insert(value);
                at = end - 1; // the closing quote may open the next match
            }
        }
        for (const auto id : script_ids) { // ascending, as the sorted hex ids
            if (std::any_of(volumes.begin(), volumes.end(), [&](const Trigger* t) { return t->id == id; })) continue;
            if (const auto it = spatial.trigger_index.find(id); it != spatial.trigger_index.end()) volumes.push_back(it->second);
        }
    }
    // ---- a `teleports` challenge's exit (v9, prepare_district.py:263)
    if (const auto exits = local_field(k.teleport_exit); exits && exits.value->array && !exits.value->array->items.empty()) {
        [&] {
            if (exits.value->array->items.size() != 1) return warn(m.id + ": Teleport with several exits");
            const Bytes raw = exits.value->array->items[0];
            if (raw.size() < 28) return warn(m.id + ": Teleport exit record too short");
            // {world RefSpec (class, key, extra), exit locator name pointer, word}
            const auto wr = world_rows.find(be64(raw, 8));
            if (wr == world_rows.end()) return warn(m.id + ": Teleport exit world unknown");
            const std::string locator = heap_string(exits.value->heap, be32(raw, 24));
            const std::string world = model.row_name(wr->second);
            const std::string stream = world_text(wr->second, Keys::w_stream);
            const Locator* found = stream.empty() ? nullptr : spatial.first(stream, locator);
            if (!found) return warn(m.id + ": Teleport exit locator missing: " + locator);
            const auto trigger = local_field(k.teleporter_trigger);
            if (!trigger || trigger.value->array || trigger.value->raw.size() < 16) return warn(m.id + ": TeleporterTrigger missing");
            const std::uint64_t volume = be64(trigger.value->raw, 8);
            if (std::none_of(volumes.begin(), volumes.end(), [&](const Trigger* t) { return t->id == volume; })) {
                // five entry volumes live in the world's own stream, not in the mission's
                const auto it = spatial.trigger_index.find(volume);
                if (it == spatial.trigger_index.end()) return warn(m.id + ": Teleport volume missing: " + hex16(volume, false));
                volumes.push_back(it->second);
            }
            missions::Mission::TeleportExit exit;
            exit.world = world;
            exit.stream = stream;
            exit.locator = locator;
            exit.transform = arrival(*found);
            exit.volume = volume;
            if (const auto title = model.field(g, k.title, scope); is_text(title)) exit.title_id = text_of(title);
            m.teleport = std::move(exit);
        }();
    }
    // ---- where its end puts the player (82D55300, 82D553B0), and whether a restart loads the world anew (82C5FF68)
    const auto says = [&](std::uint64_t key) { return number_of(model.field(g, key, scope)).is_true(); };
    if (const auto end = model.field(g, 0x89ADD2C42D6D58AEull, scope); says(attrib_hash64("EndTeleport")) && end && !end.value->array && end.value->raw.size() >= 28)
        if (const auto wr = world_rows.find(be64(end.value->raw, 8)); wr != world_rows.end())
            m.end_place = missions::Mission::EndPlace{model.row_name(wr->second), heap_string(end.value->heap, be32(end.value->raw, 24)), says(0xBD75A7E5CE4A6560ull), says(0xE9FB885383E71486ull)};
    m.fresh_world_on_restart = says(0x14B9CB1A659C5417ull);
    // ---- the sign-up start: the Location locator in the challenge's world stream, when there is exactly one
    {
        std::vector<const Locator*> located;
        for (const auto* l : info.location_matches)
            if (l->district == info.world_stream) located.push_back(l);
        if (located.size() == 1) {
            m.start = to_floats(located[0]->matrix);
            m.arrival = arrival(*located[0]);
        }
        else if (!located.empty()) warn(m.id + ": Ambiguous start locator; no position selected.");
        else if (info.location_matches.size() == 1 && !info.location_matches[0]->district.empty()) {
            // vert_skp5_01: its World is the Stadium, its Location vert_skp5_01_sign_up_univ_01 stands in University. TU3 places the
            // sign-up by the locator's name alone (0x82D54110).
            m.start = to_floats(info.location_matches[0]->matrix);
            m.signup_district = info.location_matches[0]->district;
        }
    }
    const auto volume_of = [&](const Trigger& t) {
        missions::Volume v;
        v.id = t.id;
        v.name = t.name;
        v.supported = t.supported();
        if (v.supported) {
            for (std::size_t i = 0; i < 3; ++i) {
                v.center[i] = static_cast<float>(t.center[i]);
                v.half[i] = static_cast<float>(t.half[i]);
                for (std::size_t j = 0; j < 3; ++j) v.axes[i][j] = static_cast<float>(t.axes[i][j]);
            }
        } else {
            v.unsupported_reason = "Shape missing, rounded/unsupported, or authored-AABB consistency warning; query disabled.";
            warn(m.id + ": volume " + hex16(t.id, false) + " " + t.name + ": " + v.unsupported_reason);
        }
        return v;
    };
    for (const auto* t : volumes) m.volumes.push_back(volume_of(*t));
    // ---- objectives (prepare_district.py:316-355)
    std::unordered_map<std::uint64_t, std::uint32_t> by_key; // objective key -> index (the last record of a key)
    for (std::size_t i = 0; i < objectives.size(); ++i) {
        const int r = objectives[i];
        by_key[model.col(r).key] = static_cast<std::uint32_t>(i);
        missions::Objective o;
        o.id = model.id(r);
        o.name = model.row_name(r);
        const auto def = model.field(r, Keys::objective_def, scope);
        if (def && !def.value->array && (def.value->type == k.t_objective_def || def.value->type == k.t_compiled) && def.value->raw.size() >= 12) {
            o.source = lua_source(*def.value, def.value->raw);
            if (def.value->type == k.t_objective_def && def.value->raw.size() >= 20) {
                // text slot 12, localized (export.py main: the export's strings; a DLC record: its package's first)
                const std::string slot = heap_string(def.value->heap, be32(def.value->raw, 12));
                o.label_hint = slot.empty() ? std::string() : language.mission_text(slot, model.package_of(def.owner));
                o.label_args = heap_string(def.value->heap, be32(def.value->raw, 16));
            }
        }
        if (def) o.source_record = model.id(def.owner);
        // RECOVERED TU3 constructor rule: cChallengeObjective starts with HUD row type 1 (checkbox); the Int16 > 1 makes it 0
        if (const auto row_type = model.field(r, Keys::hud_row_type, scope)) {
            const auto n = number_of(row_type);
            if (!n.is_int() || n.value < 0 || n.value > 32767) warn(m.id + "/" + o.name + ": Invalid objective HUD row Int16");
            o.checkbox_row = !n.is_int() || n.value <= 1;
            if (!o.checkbox_row) o.fraction_total = static_cast<int>(n.value);
        }
        // RECOVERED schema type: eTriggerActivationMode; mode 5 has sequence-begin/complete behaviour
        if (const auto mode = model.field(r, Keys::activation_mode, scope); mode && !mode.value->array && mode.value->raw.size() >= 4)
            o.trigger_activation_mode = be32(mode.value->raw, 0);
        if (const auto highlight = model.field(r, 0x928F9D693922D585ull, scope); highlight && !highlight.value->array && highlight.value->raw.size() >= 144)
            o.highlight_scene = heap_string(highlight.value->heap, be32(highlight.value->raw, 16));
        m.objectives.push_back(std::move(o));
    }
    // ---- objective groups (prepare_district.py:356-390)
    std::unordered_map<std::uint64_t, int> groups;
    std::unordered_map<std::uint64_t, int> failures;
    for (const int r : records) {
        if (model.col(r).class_key == k.c_group) groups[model.col(r).key] = r;
        if (model.col(r).class_key == k.c_failure) failures[model.col(r).key] = r;
    }
    struct Group {
        std::vector<std::uint32_t> members;
        std::uint32_t points{};
    };
    const auto ref_keys = [&](const Model::Field& f) {
        std::vector<std::uint64_t> out;
        if (f && f.value->array)
            for (const auto raw : f.value->array->items) out.push_back(ref_key(*f.value, raw));
        return out;
    };
    const auto objective_groups = [&](std::uint64_t field, const char* field_name, bool killed_it) {
        std::vector<Group> out;
        for (const auto key : ref_keys(model.field(g, field, scope))) {
            const auto group = groups.find(key);
            if (group == groups.end()) {
                warn(m.id + ": " + field_name + " group unresolved " + hex16(key));
                continue;
            }
            Group result;
            const auto members = ref_keys(model.field(group->second, k.objectives, scope));
            for (const auto member : members) {
                if (const auto it = by_key.find(member); it != by_key.end()) result.members.push_back(it->second);
                else warn(m.id + ": " + field_name + " objective unresolved " + hex16(member));
            }
            if (killed_it && result.members.size() != members.size()) continue; // no incomplete Kill It group with easier criteria
            if (const auto points = model.field(group->second, k.point_requirement, scope)) {
                const auto n = number_of(points);
                if (n.is_int() && n.value >= 0 && n.value <= 4294967295.0) result.points = static_cast<std::uint32_t>(n.value);
                else if (n.is_number() && n.value != 0) warn(m.id + ": Invalid group PointRequirement");
            }
            out.push_back(std::move(result));
        }
        return out;
    };
    const auto owned_refs = ref_keys(model.field(g, k.objectives_owned, scope));
    const auto owned_groups = objective_groups(k.objectives_owned, "ObjectivesOwned", false);
    for (const auto& group : owned_groups) m.owned_objectives.insert(m.owned_objectives.end(), group.members.begin(), group.members.end());
    const auto killed_it_groups = objective_groups(k.objectives_killed_it, "ObjectivesKilledIt", true);
    if (owned_refs.empty() && info.template_name == "tutorial") {
        // S3MIS020: the tutorials graph builds its group with Objectives.MakeObjectives over challenge_global_data.Objectives
        for (const auto key : ref_keys(model.field(g, k.objectives, scope)))
            if (const auto it = by_key.find(key); it != by_key.end()) m.owned_objectives.push_back(it->second);
    }
    if (owned_refs.empty() && info.template_name.find("freeskate_activities") != std::string::npos) {
        // ==== career story ==== the Own the Lot activity graphs build their group the same way: Objectives.MakeObjectives(0)
        // over challenge_global_data.Objectives; the simultaneous-trick graph replaces it in a one-skater session with
        // MakeObjectives(0, "ObjectivesSolo") (setup_challenge: SimultaneousRequired is false), so that list is the group
        // when the record has one.
        auto keys = ref_keys(model.field(g, attrib_hash64("ObjectivesSolo"), scope));
        if (keys.empty()) keys = ref_keys(model.field(g, k.objectives, scope));
        for (const auto key : keys)
            if (const auto it = by_key.find(key); it != by_key.end()) m.owned_objectives.push_back(it->second);
        m.graph_group = true;
    }
    if (owned_refs.empty() && (info.template_name.find("1ups") != std::string::npos || m.challenge_type == 2 || m.challenge_type == 19 || m.challenge_type == 51)) {
        // ==== career story ==== the 1-Up graph makes one group per skater with Objectives.MakeObjectives(id) over the shared
        // Objectives list (1up_sequence_anywhere: a landed sequence); the player's group runs these predicates. A demo (2) has one too, for
        // its card: "Stoke the crowd", which its script never completes. So has a race (19): it is never shown and decides nothing, but its
        // hints bring back who fell off the course (research/RACES.md). A Domination's (51) are its spots.
        for (const auto key : ref_keys(model.field(g, k.objectives, scope)))
            if (const auto it = by_key.find(key); it != by_key.end()) m.owned_objectives.push_back(it->second);
        m.graph_group = true;
    }
    // ---- S3MIS020: asset group, objective flow, per-objective presentation
    {
        const auto location = model.field(g, k.location, scope);
        const auto group = asset_group_of(location_name(location));
        if (m.asset_group.empty()) m.asset_group = group ? *group : m.id;
    }
    {
        // ==== career story ==== the props' operations and the world scripts: only what is in a stream the challenge has loaded counts
        // (its own groups' and its world's), as TU3 asks its trigger groups (8255EBE0) and its script instances (82D031D0)
        const auto is_loaded = [&](const std::string& group) { return std::find(loaded.begin(), loaded.end(), group) != loaded.end(); };
        if (const auto operations = model.field(g, 0x915C7BF8B06D5A58ull, scope); operations && operations.value->array) // DmoResetOperations
            for (const auto raw : operations.value->array->items) {
                if (raw.size() < 24) continue;
                const auto it = spatial.trigger_index.find(be64(raw, 16));
                if (it == spatial.trigger_index.end() || !is_loaded(it->second->group)) continue;
                if (auto v = volume_of(*it->second); v.supported) m.prop_operations.push_back({be32(raw, 0), std::move(v)});
            }
        m.redo_props_on_restart = number_of(local_field(0x53688086474E81EBull)).is_true();
        m.static_props = number_of(model.field(g, 0x198A0E276E56A9D6ull, scope)).is_true();
        for (const auto& s : spatial.mission_scripts)
            if (is_loaded(s.group)) m.world_scripts.push_back(s.script);
    }
    if (const auto flow = model.field(g, Keys::objective_flow, scope); flow && !flow.value->array && flow.value->raw.size() == 8) {
        m.flow_type = be32(flow.value->raw, 0);
        m.flow_count = be32(flow.value->raw, 4);
    }
    for (std::size_t i = 0; i < objectives.size(); ++i) {
        const int r = objectives[i];
        auto& o = m.objectives[i];
        // DisplayInHUD. The Python bundle never has it when the export names the field (see retail_catalog.hpp).
        if (const auto shown = number_of(model.field(r, Keys::display_in_hud, scope)); shown.kind == Number::boolean) o.display_in_hud = shown.is_true();
        o.hints_first = number_of(model.field(r, Keys::hints_first, scope)).is_true();
        o.master = number_of(model.field(r, Keys::master_objective, scope)).is_true();
        o.points_valid = objective_source(model.field(r, Keys::points_valid, scope));
        o.triggers = 0;
        if (const auto f = model.field(r, Keys::objective_triggers, scope); f && !f.value->array)
            for (std::size_t bit = 0; bit < 14 && bit < f.value->raw.size(); ++bit) *o.triggers |= std::uint32_t(f.value->raw[bit] != 0) << bit;
        o.activation_events = events(model.field(r, Keys::activation_events, scope));
        o.completion_events = events(model.field(r, Keys::completion_events, scope));
        o.failure_events = events(model.field(r, Keys::failure_events, scope));
        std::size_t unresolved = 0;
        for (const auto key : ref_keys(model.field(r, Keys::hint_objectives, scope))) {
            const auto f = failures.find(key);
            if (f == failures.end()) {
                ++unresolved;
                continue;
            }
            missions::HintObjective hint;
            hint.name = model.row_name(f->second);
            hint.source = objective_source(model.field(f->second, Keys::objective_def, scope));
            hint.events = events(model.field(f->second, Keys::hint_events, scope));
            o.hints.push_back(std::move(hint));
        }
        if (unresolved) warn(m.id + ": Hint objective unresolved " + o.name);
        for (const auto key : ref_keys(model.field(r, Keys::event_failures, scope))) {
            const auto f = failures.find(key);
            if (f == failures.end()) {
                warn(m.id + ": Failure objective unresolved " + o.name);
                continue;
            }
            const auto definition = model.field(f->second, Keys::objective_def, scope);
            missions::Objective::Failure failure{model.row_name(f->second), objective_source(definition), {}, true, events(model.field(f->second, Keys::hint_events, scope))};
            if (definition && definition.value->type == k.t_objective_def && definition.value->raw.size() >= 20) failure.text = heap_string(definition.value->heap, be32(definition.value->raw, 12));
            o.failures.push_back(std::move(failure));
        }
        // FailureObjectives: inline script handlers; slot 12 is the failure text GetObjectiveFailureHALText returns
        if (const auto f = model.field(r, Keys::failure_objectives, scope); f && f.value->array) {
            std::size_t n = 0;
            for (const auto raw : f.value->array->items) {
                missions::Objective::Failure failure;
                failure.name = o.name + "_failure_" + std::to_string(n++);
                if ((f.value->type == k.t_objective_def || f.value->type == k.t_compiled) && raw.size() >= 12) {
                    failure.source = lua_source(*f.value, raw);
                    if (f.value->type == k.t_objective_def && raw.size() >= 20) failure.text = heap_string(f.value->heap, be32(raw, 12));
                }
                o.failures.push_back(std::move(failure));
            }
        }
    }
    m.lot_activity_keys = ref_keys(model.field(g, attrib_hash64("OnlineFreeSkateActivities"), scope));
    if (const auto parent = model.field(g, std::uint64_t{0x9233A3E52805D3FCull}, scope); parent && !parent.value->array)
        m.lot_parent_key = ref_key(*parent.value, parent.value->raw);
    if (const auto kind = model.field(g, std::uint64_t{0x85D6B2C6AE61DD8Bull}, scope); kind && !kind.value->array && kind.value->raw.size() >= 4)
        m.lot_activity_kind = std::min(be32(kind.value->raw, 0), 5u);
    m.owned_point_requirement = owned_groups.empty() ? 0u : owned_groups.front().points;
    for (const auto& group : killed_it_groups) m.killed_it_groups.push_back({group.members, group.points});
    m.poster_goals = number_of(model.field(g, 0x858D73CD6085C8ECull, scope)).is_true();
    if (m.challenge_type == 19) { // a race: "Win the Race", "Win The Race In Under 1:05.00"
        m.own_line = language.localized("ID_OBJECTIVE_DEATH_RACE_OWN");
        if (const auto time = number_of(model.field(g, 0x59D3D4996319A190ull, scope)); time.is_number())
            m.kill_line = language.localized("ID_OBJECTIVE_DEATH_RACE_KILL") + " " + assets::HudHomScoringScreen::time_text(time.value);
    } else if (m.challenge_type == 9) { // an Own the Spot: "Beat a score of 700"
        const auto line = [&](const std::vector<Group>& list) {
            return list.empty() ? std::string() : assets::fe_format(language.localized("ID_OBJECTIVE_BEAT_SCORE"), {std::to_string(list.front().points)});
        };
        m.own_line = line(owned_groups);
        m.kill_line = line(killed_it_groups);
    }
    // A group may list the same objective record several times (the team films: "Do any 5 tricks" = a master objective and the
    // same trick objective four times); each entry is an objective of its own. Every repeat becomes a copy named "<name>@<n>".
    {
        const auto separate = [&](std::vector<std::uint32_t>& list) {
            std::unordered_map<std::uint32_t, int> seen;
            for (auto& index : list) {
                const int n = ++seen[index];
                if (n == 1) continue;
                missions::Objective copy = m.objectives[index];
                copy.name += "@" + std::to_string(n);
                m.objectives.push_back(std::move(copy));
                index = static_cast<std::uint32_t>(m.objectives.size() - 1);
            }
        };
        separate(m.owned_objectives);
        for (auto& group : m.killed_it_groups) separate(group.objectives);
    }

    return m;
}

// ---------------------------------------------------------------- 4. worlds and the Challenge Map

// prepare_district.py:80-96: one row per `world` collection (what it also writes to worlds.tsv).
struct World {
    std::string name, package_name, stream, start_locator, title;
    int package = -1;
    bool skate_park = false, parks_tab = false;
    std::uint32_t unlock = 0; // the unlockable (WORLDS) that opens a park
    missions::MapCategory category;
    std::optional<std::array<float, 16>> start;
};

std::map<std::string, World> build_worlds(const Builder& b) {
    const auto& model = b.model;
    const auto& k = keys();
    std::map<std::string, World> worlds; // by lower-case name
    std::vector<int> ordered;            // world_rows.values(): first-seen order
    {
        std::unordered_set<std::uint64_t> seen;
        for (std::uint32_t r = 0; r < model.rows.size(); ++r)
            if (model.rows[r].c->class_key == k.c_world && seen.insert(model.rows[r].c->key).second) ordered.push_back(static_cast<int>(r));
    }
    for (const int row : ordered) {
        World w;
        w.name = model.row_name(row);
        w.package = model.package_of(row);
        if (w.package >= 0) w.package_name = model.packages[static_cast<std::size_t>(w.package)].name;
        w.stream = b.world_text(row, Keys::w_stream);
        w.start_locator = b.world_text(row, Keys::w_start);
        w.skate_park = number_of(b.world_field(row, Keys::w_is_park)).is_true();
        w.parks_tab = number_of(b.world_field(row, Keys::w_parks_tab)).is_true();
        if (const auto f = b.world_field(row, Keys::w_unlock); f && f.value->raw.size() >= 8) w.unlock = be32(f.value->raw, 4); // {category, id}
        w.category = b.map_category(b.world_field(row, Keys::map_category), w.package);
        const std::string title = b.world_text(row, Keys::w_title);
        w.title = title.empty() ? std::string() : b.language.localized(title); // some world titles have no English string
        if (!w.stream.empty() && !w.start_locator.empty())
            if (const auto* l = b.spatial.first(w.stream, w.start_locator)) w.start = arrival(*l);
        // A DLC world that is not a park has no start locator in use (Art Gallery's z_ArtGallery is a 0,0,0 dummy): its start
        // is its own fe_locations row, the Challenge Map's entry to it.
        if (!w.skate_park && w.package >= 0) {
            w.start_locator.clear();
            w.start.reset();
            for (std::uint32_t r = 0; r < model.rows.size(); ++r) {
                if (model.rows[r].c->class_key != k.c_fe_locations) continue;
                const auto target = model.own(static_cast<int>(r), Keys::fe_world);
                if (!target || target.value->array || target.value->raw.size() < 8) continue;
                if (lower(model.name(ref_key(*target.value, target.value->raw))) != lower(w.name)) continue;
                const std::string name = location_name(model.own(static_cast<int>(r), Keys::fe_loc));
                if (name.empty()) continue;
                if (const auto* l = b.spatial.first(w.stream, name)) {
                    w.start_locator = name;
                    w.start = arrival(*l);
                    break;
                }
            }
        }
        worlds[lower(w.name)] = std::move(w);
    }
    return worlds;
}

void build_map(Builder& b, const std::map<std::string, World>& worlds, std::string_view district, missions::Catalog& catalog) {
    const auto& model = b.model;
    const auto& k = keys();
    const std::string district_low = lower(district);
    std::vector<std::string> unresolved;
    for (std::uint32_t r = 0; r < model.base_rows; ++r) {
        const int row = static_cast<int>(r);
        if (model.rows[r].c->class_key == k.c_map_icons)
            catalog.map_icons[model.row_name(row)] = {text_of(model.field(row, 0xFCFE787CCF2F775Eull, -1)), static_cast<float>(number_of(model.field(row, 0x2CF25B33B439DDCDull, -1)).value)};
    }
    // ---- map teleports: the base game's fe_locations of the district (prepare_district.py:474)
    for (std::uint32_t r = 0; r < model.base_rows; ++r) {
        const int row = static_cast<int>(r);
        if (model.rows[r].c->class_key != k.c_fe_locations) continue;
        const auto world = model.own(row, k.world);
        if (!world || world.value->array || world.value->raw.size() < 8 || lower(model.name(ref_key(*world.value, world.value->raw))) != district_low) continue;
        const auto location = model.own(row, k.fe_location);
        if (!location) continue;
        const std::string name = location_name(location);
        std::vector<const Locator*> matches;
        for (const auto* l : b.spatial.all(district, name))
            if (l->district == district) matches.push_back(l);
        if (matches.size() != 1) {
            b.warn("Map destination missing/ambiguous: " + model.row_name(row));
            continue;
        }
        missions::MapLocation out;
        out.id = "fe:" + model.row_name(row);
        out.title = b.language.localized(text_of(model.own(row, Keys::fe_title)), &unresolved);
        out.description = b.language.localized(text_of(model.own(row, k.description)), &unresolved);
        out.locator = name;
        out.transform = arrival(*matches[0]);
        catalog.locations.push_back(std::move(out));
    }
    // ---- the lists of the Active tab: the map_listing rows under progression_active by their order (82D0E2B0). The Completed tab has the
    // same ones. (A pack's own rows there ask for places, which are never active or completed.)
    // the export's `localized` twin of a field value: the base strings for an ID_ value (the value itself when there is none)
    const auto export_localized = [&](const std::string& value) -> std::string {
        if (!value.starts_with("ID_")) return {};
        if (auto s = b.language.base.get(value)) return *s;
        return value;
    };
    {
        const auto under = [&](std::string_view tab) {
            std::vector<std::pair<double, int>> rows;
            for (std::uint32_t r = 0; r < model.base_rows; ++r)
                if (const auto& c = *model.rows[r].c; c.class_key == k.c_map_listing && c.parent == attrib_hash64(tab))
                    rows.emplace_back(number_of(model.own(static_cast<int>(r), Keys::listing_order)).value, static_cast<int>(r));
            std::sort(rows.begin(), rows.end());
            return rows;
        };
        const auto shown = [&](int listing) {
            const auto f = model.own(listing, Keys::listing);
            return f && !f.value->array ? typed_ref(*f.value, f.value->raw).value_or(TypedRef{}) : TypedRef{};
        };
        const auto headed = [&](int listing) {
            const auto several = number_of(model.field(listing, Keys::listing_headings, -1));
            return several.is_number() && !several.is_true();
        };
        const auto completed = under("progression_completed");
        for (const auto& [order, listing] : under("progression_active")) {
            const auto target = shown(listing);
            const int row = model.target(target.cls, target.key, listing, {}, -1);
            if (row < 0) {
                b.warn("Map listing without its filter: " + model.row_name(listing));
                continue;
            }
            const std::string name = model.row_name(row);
            if (target.cls == k.c_map_category) { // the empty line
                catalog.map_filters.push_back({name, text_of(model.field(row, Keys::category_title, -1)), {}, {}});
                continue;
            }
            const auto label_field = model.field(row, Keys::filter_label, -1);
            if (!is_text(label_field)) {
                b.warn("Map filter has no retail label: " + name);
                continue;
            }
            missions::MapFilter filter;
            filter.id = name;
            const std::string label = text_of(label_field);
            filter.label = export_localized(label);
            if (filter.label.empty()) filter.label = b.language.localized(label, &unresolved);
            const std::string helper = text_of(model.field(row, Keys::filter_helper, -1));
            filter.helper = export_localized(helper);
            if (filter.helper.empty()) filter.helper = b.language.localized(trim(helper), &unresolved);
            filter.source = b.objective_source(model.field(row, Keys::filter_source, -1));
            if (filter.source.empty()) {
                b.warn("Map filter has no retail predicate: " + name);
                continue;
            }
            filter.headed[0] = headed(listing);
            for (const auto& [place, other] : completed)
                if (shown(other).key == target.key) filter.headed[1] = headed(other);
            catalog.map_filters.push_back(std::move(filter));
        }
        catalog.sort_order = b.language.any("ID_COMMON_SORTING_FORMAT").value_or(std::string()); // (82D081D4: LocalizerManager's sorting text)
    }
    // ---- the Locations tab title: the district's map_category (prepare_district.py:644)
    for (std::uint32_t r = 0; r < model.base_rows; ++r) {
        if (model.rows[r].c->class_key != k.c_map_category || model.row_name(static_cast<int>(r)) != district_low) continue;
        const std::string value = text_of(model.field(static_cast<int>(r), Keys::category_title, -1));
        catalog.location_category_title = export_localized(value);
        if (catalog.location_category_title.empty()) catalog.location_category_title = b.language.localized(value, &unresolved);
        break;
    }
    // IsLocationUnlocked (82839C38): a row that is `Unlocked`, or whose name has been unlocked. Skate School's own row never is: TU3 lists its open
    // copy `schoolstart`, a child of it with the same place.
    const auto open_from_the_start = [&](int row) {
        const auto says = [&](int r) { return number_of(model.field(r, assets::attrib_hash64("Unlocked"), model.package_of(r))).is_true(); };
        if (says(row)) return true;
        for (std::uint32_t r = 0; r < model.rows.size(); ++r)
            if (model.rows[r].c->class_key == k.c_fe_locations && model.rows[r].c->parent == model.col(row).key && says(static_cast<int>(r))) return true;
        return false;
    };
    // ---- v8: the Locations tab districts in the retail listing order (progression_locations_* map_listings, order field
    // 982BD1EAE2334504), base and DLC. Each is a map_filter: label, helper, members = the fe_locations whose World is the world
    // its Lua filter names (IsLocationInWorld); the skate.Park group's filter runs over the world records.
    std::unordered_map<std::uint64_t, int> listing_filters;
    std::vector<std::pair<double, int>> listings;
    for (std::uint32_t r = 0; r < model.rows.size(); ++r) {
        const int row = static_cast<int>(r);
        if (model.rows[r].c->class_key == k.c_map_filter) listing_filters.try_emplace(model.rows[r].c->key, row);
        if (model.rows[r].c->class_key != k.c_map_listing || model.row_name(row).find("ression_locations_") == std::string::npos) continue;
        const auto order = number_of(model.own(row, Keys::listing_order));
        if (!order.is_number()) {
            b.warn("Locations listing without an order: " + model.row_name(row));
            continue;
        }
        listings.emplace_back(order.value, row);
    }
    std::stable_sort(listings.begin(), listings.end(), [](const auto& a, const auto& c) { return a.first < c.first; });
    std::vector<const World*> parks_order;
    for (const auto& [name, w] : worlds) parks_order.push_back(&w);
    std::stable_sort(parks_order.begin(), parks_order.end(), [](const World* a, const World* c) {
        return a->package_name != c->package_name ? a->package_name < c->package_name : a->name < c->name;
    });
    for (const auto& [order, listing] : listings) {
        int filter = -1;
        if (const auto target = model.own(listing, Keys::listing); target && !target.value->array && target.value->raw.size() >= 8)
            if (const auto it = listing_filters.find(ref_key(*target.value, target.value->raw)); it != listing_filters.end()) filter = it->second;
        const std::string source = filter >= 0 ? b.objective_source(model.own(filter, Keys::filter_source)) : std::string();
        // re.search(r'IsLocationInWorld\(\s*item,\s*"([a-z_]+)"', source)
        std::string world;
        for (std::size_t at = source.find("IsLocationInWorld("); at != std::string::npos && world.empty(); at = source.find("IsLocationInWorld(", at + 1)) {
            std::size_t p = at + 18;
            while (p < source.size() && std::isspace(static_cast<unsigned char>(source[p]))) ++p;
            if (source.compare(p, 5, "item,") != 0) continue;
            p += 5;
            while (p < source.size() && std::isspace(static_cast<unsigned char>(source[p]))) ++p;
            if (p >= source.size() || source[p] != '"') continue;
            std::size_t end = ++p;
            while (end < source.size() && ((source[end] >= 'a' && source[end] <= 'z') || source[end] == '_')) ++end;
            if (end > p && end < source.size() && source[end] == '"') world = source.substr(p, end - p);
        }
        missions::MapDistrict out;
        if (filter >= 0) {
            out.title = b.language.localized(text_of(model.own(filter, Keys::filter_label)), &unresolved);
            out.helper = b.language.localized(trim(text_of(model.own(filter, Keys::filter_helper))), &unresolved);
        }
        if (filter >= 0 && world.empty() && source.find("item.IsSkatePark == true") != std::string::npos &&
            source.find("item.AllowInSkateParksTab == true") != std::string::npos) {
            for (const auto* w : parks_order) {
                if (!(w->skate_park && w->parks_tab)) continue;
                if (!w->start) {
                    b.warn("Park start locator missing: " + w->name + " " + w->start_locator);
                    continue;
                }
                missions::MapLocation location;
                location.id = "park:" + w->name;
                location.title = w->title;
                location.locator = w->start_locator;
                location.transform = *w->start;
                location.category = w->category;
                location.unlock_category = assets::unlock_worlds;
                location.unlock = w->unlock;
                out.locations.push_back(std::move(location));
            }
            catalog.map_districts.push_back(std::move(out));
            continue;
        }
        if (filter < 0 || world.empty()) {
            b.warn("Locations listing not packed (not an fe_locations filter): " + model.row_name(listing));
            continue;
        }
        std::string stream = world;
        if (const auto w = worlds.find(world); w != worlds.end() && !w->second.stream.empty()) stream = w->second.stream;
        std::string member_district;
        for (std::uint32_t r = 0; r < model.rows.size(); ++r) {
            const int row = static_cast<int>(r);
            if (model.rows[r].c->class_key != k.c_fe_locations) continue;
            const auto target = model.own(row, Keys::fe_world);
            if (!target || target.value->array || target.value->raw.size() < 8 || lower(model.name(ref_key(*target.value, target.value->raw))) != world) continue;
            const std::string name = location_name(model.own(row, Keys::fe_loc));
            const auto& matches = b.spatial.all(stream, name);
            if (matches.size() != 1) {
                b.warn("Map destination missing/ambiguous: " + model.row_name(row) + " (" + world + ")");
                continue;
            }
            missions::MapLocation location;
            location.id = "fe:" + model.row_name(row);
            location.title = b.language.localized(text_of(model.own(row, Keys::fe_title)), &unresolved);
            location.description = b.language.localized(text_of(model.own(row, Keys::fe_description)), &unresolved);
            location.locator = name;
            location.transform = arrival(*matches[0]);
            if (!open_from_the_start(row)) location.unlock = assets::native_unlock_name_hash(model.row_name(row)); // (category LOCATIONS)
            if (out.locations.empty()) member_district = matches[0]->district;
            out.locations.push_back(std::move(location));
        }
        out.world = out.locations.empty() ? stream : member_district;
        catalog.map_districts.push_back(std::move(out));
    }
    for (auto& text : unresolved) b.warn(std::move(text));
}

// ---------------------------------------------------------------- 5. the career operations

// prepare_district.py:505-640. The progression state graphs' handlers are Lua 5.1 bytecode (Attrib::Blob payloads); the packer
// "follows" them statically: the straight-line calls of each handler, forward if / else blocks around reward unlocks, and the
// chain of state changes to `complete`.
struct HandlerInfo {
    lua_static::Handler code;
    std::string source; // "logic/bytecode/<sha256>.luac", the export's file name of the chunk
    bool dlc = false;
};

void build_progression(Builder& b, const std::unordered_map<std::uint64_t, std::string>& mission_keys, missions::Catalog& catalog, RetailCatalogStats& stats) {
    const auto& model = b.model;
    const auto& k = keys();
    // the progression rows in the export's order: the base banks, then each package's own
    std::vector<std::pair<int, int>> rows; // row, scope
    for (std::uint32_t r = 0; r < model.base_rows; ++r) rows.emplace_back(static_cast<int>(r), -1);
    for (std::size_t p = 0; p < model.packages.size(); ++p)
        for (std::uint32_t r = model.package_rows[p].first; r < model.package_rows[p].second; ++r) rows.emplace_back(static_cast<int>(r), static_cast<int>(p));
    std::map<std::string, HandlerInfo> handlers;
    std::unordered_map<std::uint64_t, std::vector<std::string>> groups;      // progression_group key -> member challenge names
    std::unordered_map<std::string, std::vector<std::string>> group_names;   // ... by group name
    for (const auto& [row, scope] : rows) {
        const auto cls = model.col(row).class_key;
        if (cls == k.c_prog_handler) {
            const auto chunk = model.field(row, Keys::handler_chunk, scope);
            if (!chunk || chunk.value->array || chunk.value->type != k.t_blob) continue;
            const auto bytes = assets::ChallengeDb::blob(*chunk.value);
            if (bytes.size() < 4 || bytes[0] != 0x1B || bytes[1] != 'L' || bytes[2] != 'u' || bytes[3] != 'a') continue;
            try {
                HandlerInfo info;
                info.code = lua_static::analyse(bytes);
                info.source = "logic/bytecode/" + assets::world_sha256_hex(bytes) + ".luac";
                info.dlc = scope >= 0;
                handlers[model.row_name(row)] = std::move(info);
            } catch (const std::exception& error) {
                ++stats.lua_chunk_errors;
                b.warn("progression handler " + model.row_name(row) + ": " + error.what());
            }
        } else if (cls == k.c_prog_group) {
            // field EC1C213BBDBF1A68: the member challenges (RECOVERED kind 1 trigger data)
            std::vector<std::string> names;
            if (const auto members = model.field(row, Keys::group_members, scope); members && members.value->array)
                for (const auto raw : members.value->array->items)
                    if (const auto key = ref_key(*members.value, raw)) names.push_back(model.name(key));
            groups[model.col(row).key] = names;
            group_names[model.row_name(row)] = std::move(names);
        }
    }
    // Calls the packed operations (missions::CareerProgression, the fallback without a retail career) leave out; a handler using them
    // is still packed for its other operations. The retail career runs the graphs themselves (challenge::Progression) and acts on all
    // of them but GrantAchievement (Xbox LIVE), SendMessage (the online feed) and Hide / UnhideScreen (a black hold around the
    // billboard cutscenes): research/CAREER_STORY.md 50. ChallengeStatus.ActivateChallengeGroup(name) is packed as an
    // ActivateChallenge of every member of that progression_group (INFERRED from the group data).
    static const std::set<std::string_view> not_ported{"TeamBrand.UnlockTier", "Achievement.GrantAchievement", "SkateFeed.SendMessage", "Notifications101.Show101",
                                                       "Unlock.MilestoneEarned", "Unlock.UnlockTeammate", "Progression.HideScreen", "Progression.UnhideScreen",
                                                       "TeamBrand.LoadChallengeCareerPhoto", "TeamBrand.UnloadChallengeCareerPhoto", "Discovery.AllowDiscovery"};
    static const std::set<std::string_view> methods{"ChallengeStatus.ActivateChallenge", "ChallengeStatus.DeactivateChallenge", "Actions.ActivateAction",
                                                    "SignUp.SetAutoSignUp", "Unlock.UnlockProgressionReward"};
    static const std::set<std::string_view> change_calls{"ChangeState", "Events.DeferEventsAndChangeState", "Events.ExecuteEventsAndChangeState"};
    const auto allowed = [&](const std::string& call) {
        return methods.contains(call) || not_ported.contains(call) || change_calls.contains(call) || call == "ChallengeStatus.ActivateChallengeGroup" ||
               call == "ChallengeStatus.GetChallengeCompletionLevel";
    };
    const auto operations = [&](const HandlerInfo& handler) {
        std::vector<missions::ProgressionOperation> ops;
        for (const auto* c : handler.code.straight()) {
            if (c->args.empty() || !c->args[0].is_string()) continue;
            if (methods.contains(c->name)) ops.push_back({c->name, c->args[0].text});
            else if (c->name == "ChallengeStatus.ActivateChallengeGroup")
                if (const auto it = group_names.find(c->args[0].text); it != group_names.end())
                    for (const auto& member : it->second) ops.push_back({"ChallengeStatus.ActivateChallenge", member});
        }
        return ops;
    };
    // A handler whose only control flow is forward if / else blocks around reward unlocks (photo_univ_05_complete, RECOVERED
    // bytecode PCs 169-188) still runs its straight-line calls on every path; loops, backward jumps or other calls in a branch
    // keep it out.
    const auto packable = [&](const HandlerInfo& handler) {
        if (!handler.code.any_control_flow()) return true;
        if (!handler.code.branch) return false;
        for (const auto& c : handler.code.calls)
            if (c.prototype != "root" && c.prototype != "root/0") return false;
        for (const auto* c : handler.code.conditional())
            if (c->name != "Unlock.UnlockProgressionReward" && !not_ported.contains(c->name)) return false;
        return true;
    };
    // ---- the career start: the starting graph's initial handler, then each DLC pack's *_starting_stategraph (INFERRED: the
    // game enters each mounted pack's starting graph)
    const auto start = handlers.find("progression_stategraph/starting_stategraph/initial/stateenter");
    if (start == handlers.end()) throw std::runtime_error("retail catalog: the progression bank has no starting_stategraph initial handler");
    if (start->second.code.any_control_flow()) b.warn("the career's starting graph has control flow");
    catalog.career_start = operations(start->second);
    for (const auto& [name, handler] : handlers) {
        if (!handler.dlc || !name.ends_with("_starting_stategraph/initial/stateenter")) continue;
        if (handler.code.any_control_flow()) {
            b.warn("DLC starting graph has control flow; not packed: " + name);
            continue;
        }
        auto ops = operations(handler);
        std::move(ops.begin(), ops.end(), std::back_inserter(catalog.career_start));
    }
    // ---- completion actions: every Observatory::tObservatoryTrigger (24 bytes: u32 kind, u32 pad, u64 target, u64 value;
    // RECOVERED 82C1CA48) and the operations of the action's state graph
    std::unordered_set<std::string> action_ids;
    for (const auto& [row, scope] : rows) {
        if (model.col(row).class_key != k.c_prog_action) continue;
        const std::string id = model.row_name(row);
        std::vector<missions::ObservatoryTrigger> triggers;
        std::string mission;
        bool packed = true;
        if (const auto f = model.field(row, Keys::action_triggers, scope); f && f.value->array)
            for (const auto raw : f.value->array->items) {
                if (raw.size() != 24) {
                    packed = false;
                    break;
                }
                missions::ObservatoryTrigger trigger;
                trigger.kind = be32(raw, 0);
                const std::uint64_t target = be64(raw, 8);
                trigger.value = be64(raw, 16);
                if (trigger.kind == 2) { // challenge `target` completed (any tier)
                    const auto found = mission_keys.find(target);
                    trigger.ids.push_back(found == mission_keys.end() ? hex16(target) : found->second);
                    if (mission.empty()) mission = trigger.ids.front();
                } else if (trigger.kind == 1) { // at least `value` completed challenges of progression_group `target`
                    const auto group = groups.find(target);
                    if (group == groups.end()) {
                        packed = false;
                        break;
                    }
                    trigger.ids = group->second;
                }
                triggers.push_back(std::move(trigger));
            }
        if (!packed) continue;
        std::string graph;
        if (const auto f = model.field(row, k.state_graph, scope); f && !f.value->array && f.value->raw.size() >= 8) graph = model.name(ref_key(*f.value, f.value->raw));
        const auto first = handlers.find("progression_stategraph/" + graph + "/initial/stateenter");
        if (first == handlers.end() || !packable(first->second)) continue;
        // Straight-line handlers with the supported callback surface; a state change is followed through a chain of such states
        // to `complete` (S3MIS020).
        std::vector<missions::ProgressionOperation> ops;
        const HandlerInfo* handler = &first->second;
        std::string state = "initial";
        std::set<std::string> seen;
        bool ok = true;
        for (;;) {
            const auto straight = handler->code.straight();
            if (std::any_of(straight.begin(), straight.end(), [&](const lua_static::Call* c) { return !allowed(c->name); })) {
                ok = false;
                break;
            }
            for (const auto* c : handler->code.conditional()) b.warn(id + ": Completion-level branch not packed: " + c->name);
            for (const auto* c : straight)
                if (not_ported.contains(c->name)) b.warn(id + ": Not ported (career operations still packed): " + c->name);
            std::vector<const std::vector<lua_static::Value>*> changes;
            for (const auto& c : handler->code.calls)
                if (change_calls.contains(c.name)) changes.push_back(&c.args);
            auto state_ops = operations(*handler);
            std::move(state_ops.begin(), state_ops.end(), std::back_inserter(ops));
            if (changes.empty() && state != "initial") {
                // A state that waits for its presentation to finish (photo_anyw_11 billboard_1_celebration: the TeamBrand photo
                // screen sends challengeteambrandimagecomplete, whose handler checks message.RequestID == vars.RequestID and
                // changes state; RECOVERED bytecode). The port shows no such screen: its completion message is assumed (INFERRED)
                // for hudcomplete / challengeteambrandimagecomplete handlers whose only call is one literal state change.
                std::vector<const HandlerInfo*> waits;
                for (const char* message : {"hudcomplete", "challengeteambrandimagecomplete"})
                    if (const auto it = handlers.find("progression_stategraph/" + graph + "/" + state + "/" + message); it != handlers.end()) waits.push_back(&it->second);
                if (waits.size() == 1 && waits[0]->code.calls.size() == 1 && change_calls.contains(waits[0]->code.calls[0].name) &&
                    waits[0]->code.calls[0].args.size() == 1 && waits[0]->code.calls[0].args[0].is_string()) {
                    changes.push_back(&waits[0]->code.calls[0].args);
                    b.warn(id + ": Presentation wait in state " + state + " assumed complete (screen not ported)");
                }
            }
            if (changes.size() != 1 || changes[0]->size() != 1 || !(*changes[0])[0].is_string()) {
                ok = state != "initial";
                break;
            }
            const std::string next = (*changes[0])[0].text;
            if (next == "complete" || seen.contains(next)) break;
            seen.insert(next);
            const auto following = handlers.find("progression_stategraph/" + graph + "/" + next + "/stateenter");
            if (following == handlers.end() || !packable(following->second)) {
                // e.g. film_univ_05's trigger_baton_pass NIS: presentation the port does not run
                b.warn(id + ": Completion action continues to state " + next + " (not ported); the earlier operations are applied");
                break;
            }
            handler = &following->second;
            state = next;
        }
        if (!ok) continue;
        if (!action_ids.insert(id).second) {
            b.warn("Duplicate career action " + id + " (the first is kept)");
            continue;
        }
        missions::CompletionAction action;
        action.id = id;
        action.mission = mission;
        action.source = first->second.source;
        action.operations = std::move(ops);
        action.triggers = std::move(triggers);
        catalog.completion_actions.push_back(std::move(action));
    }
}

} // namespace

missions::Catalog build_retail_catalog(const assets::ChallengeDb& db, const RetailCatalogOptions& options, std::vector<std::string>* warnings_out,
                                       RetailCatalogStats* stats_out) {
    const double t0 = now_ms();
    RetailCatalogStats stats;
    std::vector<std::string> warnings, spatial_warnings;
    const unsigned workers = options.workers ? options.workers : std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    static constexpr std::string_view district = "DIST_University"; // prepare_district.py --district default (the Locations tab's home)

    // ---- the vaults (parsed in parallel) while the archives' spatial data is read on another thread
    Model model = init_model(db, options, warnings);
    Spatial spatial;
    std::exception_ptr spatial_error;
    std::thread spatial_thread([&] {
        const double t = now_ms();
        try {
            load_spatial(model, options, workers, spatial, spatial_warnings);
        } catch (...) {
            spatial_error = std::current_exception();
        }
        stats.spatial_ms = now_ms() - t;
    });
    try {
        const double t = now_ms();
        load_rows(model, workers, warnings);
        stats.vaults_ms = now_ms() - t;
    } catch (...) {
        spatial_thread.join();
        throw;
    }
    spatial_thread.join();
    if (spatial_error) std::rethrow_exception(spatial_error);
    std::move(spatial_warnings.begin(), spatial_warnings.end(), std::back_inserter(warnings));
    stats.vaults = model.vaults.size();
    stats.rows = model.rows.size();
    stats.trigger_volumes = spatial.trigger_index.size();
    stats.mission_locators = spatial.mission_locators.size();
    for (const auto& l : spatial.mission_locators) stats.mission_locator_rows.push_back({l.group, l.name, l.matrix});
    stats.mission_splines = spatial.mission_splines.size();
    stats.global_locators = spatial.base_locators.size();
    for (const auto& p : spatial.package_locators) stats.global_locators += p.size();

    // ---- names (the vaults' summary reports: collection names such as progression_stategraph/<graph>/<state>/<message>) and
    // the English strings
    double t = now_ms();
    Language language;
    {
        const auto add_reports = [&](const assets::BigArchive& big) {
            for (const auto& e : big.entries()) {
                const std::string p = lower(e.path);
                if (!p.starts_with("data/db/") || !p.ends_with("summaryreport.txt")) continue;
                if (p.find("/challenge_local_data/") != std::string::npos || p.find("/challenge_stategraph/") != std::string::npos) continue;
                const auto text = big.read(e);
                model.report_names.add_summary_report({reinterpret_cast<const char*>(text.data()), text.size()});
            }
        };
        try {
            add_reports(assets::BigArchive(options.game_data / "big" / "db.big"));
        } catch (const std::exception& error) {
            warnings.push_back(std::string("db.big summary reports: ") + error.what());
        }
        // export.py scan_assets: the first English histogram and every English category chunk (only miscboot.big holds them)
        std::vector<std::unique_ptr<assets::BigArchive>> archives;
        for (const char* name : {"fedata.big", "fedynamic.big", "miscboot.big"}) {
            try {
                archives.push_back(std::make_unique<assets::BigArchive>(options.game_data / "big" / name));
            } catch (const std::exception&) {
            }
        }
        std::vector<const assets::BigArchive*> base;
        for (const auto& a : archives) base.push_back(a.get());
        language.base.add(base, true);
        language.package.resize(model.packages.size());
        for (std::size_t p = 0; p < model.packages.size(); ++p) {
            const auto& package = model.packages[p];
            if (!package.archive || !package.has_database) continue;
            try {
                add_reports(*package.archive);
                language.package[p].add({package.archive.get()}, false);
            } catch (const std::exception& error) {
                warnings.push_back(package.big.filename().string() + " strings: " + error.what());
            }
        }
    }
    stats.strings_ms = now_ms() - t;

    Builder b{model, spatial, language, warnings};
    const auto& k = keys();
    for (std::uint32_t r = 0; r < model.rows.size(); ++r) {
        const auto& c = *model.rows[r].c;
        if (c.class_key == k.c_world) b.world_rows.try_emplace(c.key, static_cast<int>(r));
        if (r >= model.base_rows) continue; // prepare_district.py reads the ribbon records from the base collections only
        if (c.class_key == k.c_ribbon_indicator) b.ribbon_indicators[c.key] = static_cast<int>(r);
        if (c.class_key == k.c_ribbon_spline) b.ribbon_splines[c.key] = static_cast<int>(r);
    }

    // ---- the challenges: every `challenges` row of the base banks, then of each package (export.py's mission index, sorted by
    // world, template and id); packed when the challenge has a world stream, or is an Anywhere photo (prepare_district.py:40)
    t = now_ms();
    missions::Catalog catalog;
    catalog.district = std::string(district);
    catalog.format_version = 22;
    std::vector<MissionRow> selected;
    std::unordered_map<std::uint64_t, std::string> mission_keys; // challenge key -> id, the first row of a key
    // ==== career story ==== the locators and each challenge row's spot, for retail_npcs.cpp (RetailCatalogStats)
    std::unordered_map<const Locator*, std::uint32_t> locator_index;
    {
        const auto expose = [&](const std::vector<Locator>& list, int package) {
            for (const auto& l : list) {
                locator_index.emplace(&l, static_cast<std::uint32_t>(stats.locators.size()));
                stats.locators.push_back({l.district, l.name, l.matrix, package, arrival(l)});
            }
        };
        expose(spatial.base_locators, -1);
        for (std::size_t p = 0; p < spatial.package_locators_deduped.size(); ++p) expose(spatial.package_locators_deduped[p], static_cast<int>(p));
    }
    const auto collect = [&](std::uint32_t first, std::uint32_t last, int scope) {
        std::vector<MissionRow> rows;
        for (std::uint32_t r = first; r < last; ++r) {
            if (model.rows[r].c->class_key != k.c_challenges) continue;
            auto info = b.index_row(static_cast<int>(r), scope);
            {
                RetailCatalogStats::ChallengeSpot spot{info.id, info.template_name, info.world, info.world_stream, info.locator, scope, true, {}};
                spot.shipped = !(scope >= 0 && !info.world_stream.empty() && !spatial.shipped_streams.contains(lower(info.world_stream)));
                for (const auto* l : info.location_matches)
                    if (const auto it = locator_index.find(l); it != locator_index.end()) spot.location_matches.push_back(it->second);
                stats.spots.push_back(std::move(spot));
            }
            // A DLC challenge whose world stream ships in no archive is unreachable (the 22 Danny Way's Greatest Hits challenges
            // of dist_dannywaydlc; export_dlc_missions.py validation).
            if (scope >= 0 && !info.world_stream.empty() && !spatial.shipped_streams.contains(lower(info.world_stream))) continue;
            rows.push_back(std::move(info));
        }
        std::stable_sort(rows.begin(), rows.end(), [](const MissionRow& x, const MissionRow& y) {
            return std::tie(x.world, x.template_name, x.id) < std::tie(y.world, y.template_name, y.id);
        });
        for (auto& info : rows) {
            mission_keys.try_emplace(model.col(info.row).key, info.id);
            // (==== career story ==== and the Anywhere films: the teammates' team films film_anyw_*, activated by the progression when
            // a teammate joins; they were left out with the other world-less rows)
            if (!info.world_stream.empty() || info.template_name == "anywhere_photos" || info.template_name == "anywhere_films") selected.push_back(std::move(info));
        }
    };
    collect(0, model.base_rows, -1);
    for (std::size_t p = 0; p < model.packages.size(); ++p)
        if (model.packages[p].has_database) collect(model.package_rows[p].first, model.package_rows[p].second, static_cast<int>(p));
    std::unordered_set<std::string> ids;
    for (const auto& info : selected) {
        auto mission = b.build(info);
        if (!mission) continue;
        if (!ids.insert(mission->id).second) {
            b.warn("Duplicate challenge id " + mission->id + " (the first is kept)");
            continue;
        }
        if (info.scope >= 0) stats.mission_package[mission->id] = model.packages[static_cast<std::size_t>(info.scope)].name;
        catalog.missions.push_back(std::move(*mission));
    }
    stats.missions_ms = now_ms() - t;

    // ==== career story ==== every named place, for the graphs' AI.RepositionAI and the objectives' teleports
    for (const auto& l : spatial.mission_locators) catalog.add_locator(l.name, {l.group, false, l.matrix, l.slots});
    for (const auto& l : spatial.base_locators) catalog.add_locator(l.name, {l.district, true, to_floats(l.matrix), l.slots});
    for (const auto& package : spatial.package_locators_deduped)
        for (const auto& l : package) catalog.add_locator(l.name, {l.district, true, to_floats(l.matrix), l.slots});

    // ---- the Challenge Map
    t = now_ms();
    const auto worlds = build_worlds(b);
    build_map(b, worlds, district, catalog);
    stats.map_ms = now_ms() - t;

    // ---- the career operations
    t = now_ms();
    build_progression(b, mission_keys, catalog, stats);
    stats.progression_ms = now_ms() - t;

    stats.total_ms = now_ms() - t0;
    if (warnings_out) *warnings_out = std::move(warnings);
    if (stats_out) *stats_out = std::move(stats);
    return catalog;
}

} // namespace skate3::challenge
