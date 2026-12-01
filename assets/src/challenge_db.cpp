// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/assets/challenge_db.hpp"
#include <algorithm>
#include <cctype>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <unordered_set>

namespace skate3::assets {
namespace {
std::string lower(std::string_view text) {
    std::string out(text);
    for (auto& c : out) {
        if (c == '\\') c = '/';
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}
std::string strip_extension(std::string path) {
    const auto slash = path.find_last_of('/');
    const auto dot = path.find_last_of('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) path.resize(dot);
    return path;
}
std::string file_name(std::string_view path) {
    const auto slash = path.find_last_of('/');
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}
std::uint32_t be32(std::span<const std::uint8_t> s, std::size_t at) {
    return std::uint32_t(s[at]) << 24 | std::uint32_t(s[at + 1]) << 16 | std::uint32_t(s[at + 2]) << 8 | s[at + 3];
}
std::uint64_t be64(std::span<const std::uint8_t> s, std::size_t at) { return std::uint64_t(be32(s, at)) << 32 | be32(s, at + 4); }
// The vaults a reference falls back to (TU3's Attrib database is global; these are loaded for the whole game). The framework
// vault holds the local data of nine freeskate_park_* challenges and `tutorial`, whose references name a vault file that is
// not shipped.
constexpr std::string_view kMainBanks[] = {"data/db/challengebanks/main", "data/db/progressionbanks/main", "data/db/challenge_local_data_framework", "data/db/skatercollections"};
} // namespace

struct ChallengeDb::Vault {
    const BigArchive* archive{};
    const BigEntry* vlt{};
    const BigEntry* bin{};
    std::string path;
    mutable std::once_flag once;
    mutable std::optional<AttribDatabase> db;
};

// parent(): the pack-vault answers per (db, class, key); dropped with the db.
static std::mutex g_pack_parent_guard;
static std::map<std::tuple<const ChallengeDb*, std::uint64_t, std::uint64_t>, ChallengeDb::Ref> g_pack_parents;

ChallengeDb::~ChallengeDb() {
    const std::scoped_lock lock(g_pack_parent_guard);
    std::erase_if(g_pack_parents, [this](const auto& entry) { return std::get<0>(entry.first) == this; });
}

ChallengeDb::ChallengeDb(const std::filesystem::path& db_big, const std::vector<std::filesystem::path>& dlc_bigs) {
    archives_.push_back(std::make_unique<BigArchive>(db_big));
    const auto& base = *archives_.front();
    const auto read = [&](std::string_view path) {
        const auto* e = base.find(path);
        if (!e) throw std::runtime_error("db.big: missing " + std::string(path));
        return base.read(*e);
    };
    schema_vlt_ = read("data/db/skaterschema.vlt");
    schema_bin_ = read("data/db/skaterschema.bin");
    if (const auto* report = base.find("data/db/skaterschema_summaryreport.txt")) {
        const auto text = base.read(*report);
        names_.add_summary_report({reinterpret_cast<const char*>(text.data()), text.size()});
    }
    const auto add_archive = [&](const BigArchive& big, const std::string& package) {
        for (const auto& e : big.entries()) {
            const auto path = lower(e.path);
            if (!path.starts_with("data/db/") || !path.ends_with(".vlt") || path.find("skaterschema") != std::string::npos) continue;
            const auto* bin = big.find(e.path.substr(0, e.path.size() - 4) + ".bin");
            if (!bin) continue;
            auto vault = std::make_unique<Vault>();
            vault->archive = &big;
            vault->vlt = &e;
            vault->bin = bin;
            vault->path = strip_extension(path);
            const auto existing = by_path_.find(vault->path);
            if (existing != by_path_.end()) { // a pack's vault of the same path replaces the base game's
                infos_[existing->second].package = package;
                vaults_[existing->second] = std::move(vault);
                continue;
            }
            by_path_.emplace(vault->path, vaults_.size());
            by_name_.emplace(file_name(vault->path), vaults_.size());
            infos_.push_back({vault->path, package});
            vaults_.push_back(std::move(vault));
        }
    };
    add_archive(base, {});
    for (const auto& pack : dlc_bigs) {
        try {
            archives_.push_back(std::make_unique<BigArchive>(pack));
        } catch (const std::exception&) {
            continue;
        }
        add_archive(*archives_.back(), pack.stem().string());
    }
}

const ChallengeDb::Vault* ChallengeDb::resolve(std::string_view vault) const {
    auto key = strip_extension(lower(vault));
    if (const auto it = by_path_.find(key); it != by_path_.end()) return vaults_[it->second].get();
    if (const auto it = by_path_.find("data/db/" + key); it != by_path_.end()) return vaults_[it->second].get();
    const auto name = file_name(key);
    const auto range = by_name_.equal_range(name);
    if (range.first == range.second) return nullptr;
    if (std::next(range.first) == range.second) return vaults_[range.first->second].get();
    // Several vaults share the file name (main: challengebanks / progressionbanks): take the one whose path ends with `key`.
    for (auto it = range.first; it != range.second; ++it)
        if (vaults_[it->second]->path.ends_with("/" + key)) return vaults_[it->second].get();
    return nullptr;
}

std::string ChallengeDb::vault_path(std::string_view vault) const {
    const auto* v = resolve(vault);
    return v ? v->path : std::string();
}

const AttribDatabase* ChallengeDb::vault(std::string_view vault) const {
    const auto* v = resolve(vault);
    if (!v) return nullptr;
    std::call_once(v->once, [&] {
        try {
            v->db.emplace(AttribDatabase::load(schema_vlt_, schema_bin_, v->archive->read(*v->vlt), v->archive->read(*v->bin), names_));
        } catch (const std::exception&) {
            v->db.reset();
        }
    });
    return v->db ? &*v->db : nullptr;
}

ChallengeDb::Ref ChallengeDb::find(std::string_view vault_name, std::uint64_t class_key, std::uint64_t key) const {
    const auto path = vault_path(vault_name);
    const auto* db = path.empty() ? nullptr : vault(path);
    if (!db) return {};
    const auto* collection = db->find_collection(class_key, key);
    return collection ? Ref{db, collection, path} : Ref{};
}

ChallengeDb::Ref ChallengeDb::find(std::string_view vault_name, std::string_view class_name, std::string_view name) const {
    return find(vault_name, attrib_hash64(class_name), attrib_hash64(name));
}

ChallengeDb::Ref ChallengeDb::follow(const Ref& from, std::span<const std::uint8_t> raw, std::span<const std::uint8_t> heap) const {
    if (raw.size() < 24) return {};
    const auto class_key = be64(raw, 0), key = be64(raw, 8);
    if (key == 0) return {};
    if (raw.size() >= 32) {
        const auto pointer = be32(raw, 24);
        if (pointer != 0 && pointer < heap.size()) {
            const auto* begin = reinterpret_cast<const char*>(heap.data()) + pointer;
            const auto* end = reinterpret_cast<const char*>(heap.data()) + heap.size();
            const std::string name(begin, std::find(begin, end, '\0'));
            if (!name.empty())
                if (auto ref = find(name, class_key, key)) return ref;
        }
    }
    if (!from.vault.empty())
        if (auto ref = find(from.vault, class_key, key)) return ref;
    for (const auto bank : kMainBanks)
        if (auto ref = find(bank, class_key, key)) return ref;
    return {};
}

std::vector<ChallengeDb::Ref> ChallengeDb::follow_all(const Ref& from, const AttribValue& value) const {
    std::vector<Ref> out;
    if (value.array) {
        out.reserve(value.array->items.size());
        for (const auto& item : value.array->items) out.push_back(follow(from, item, value.heap));
    } else {
        out.push_back(follow(from, value.raw, value.heap));
    }
    return out;
}

ChallengeDb::Ref ChallengeDb::parent(const Ref& ref) const {
    if (!ref || !ref.collection->parent) return {};
    const auto class_key = ref.collection->class_key, key = ref.collection->parent;
    Ref next = find(ref.vault, class_key, key);
    for (std::size_t i = 0; !next && i < std::size(kMainBanks); ++i) next = find(kMainBanks[i], class_key, key);
    if (next) return next;
    // ==== career story ==== a DLC record's parent is a template in one of its pack's own vaults (RECOVERED from the packs:
    // data/db/dlc_mmcn_local_data_framework, data/db/dlc_dwgh_local_data_framework,
    // data/db/challenge_local_data/dlc_play_freeskate_activities_simultrick, the packs' banks). Without it the record loses
    // every inherited field (a pack's challenges read TimeLimit as nothing and CountdownDelay from nowhere). The pack vaults
    // are searched once per (class, key); the answer, found or not, is kept.
    const std::scoped_lock lock(g_pack_parent_guard);
    const auto [it, fresh] = g_pack_parents.try_emplace({this, class_key, key});
    if (fresh)
        for (const auto& info : infos_) {
            if (info.package.empty()) continue;
            if ((it->second = find(info.path, class_key, key))) break;
        }
    return it->second;
}

const AttribValue* ChallengeDb::field(const Ref& ref, std::uint64_t key, Ref* owner) const {
    Ref at = ref;
    std::unordered_set<const AttribCollection*> seen;
    while (at) {
        if (const auto* value = at.collection->own(key)) {
            if (owner) *owner = at;
            return value;
        }
        if (!seen.insert(at.collection).second) return nullptr;
        at = parent(at);
    }
    return nullptr;
}

std::span<const std::uint8_t> ChallengeDb::blob(std::span<const std::uint8_t> raw, std::span<const std::uint8_t> heap) {
    if (raw.size() < 8) return {};
    const auto size = be32(raw, 0), pointer = be32(raw, 4);
    if (size == 0 || pointer > heap.size() || size > heap.size() - pointer) return {};
    return heap.subspan(pointer, size);
}

std::span<const std::uint8_t> ChallengeDb::blob(const AttribValue& value) { return blob(value.raw, value.heap); }

} // namespace skate3::assets
