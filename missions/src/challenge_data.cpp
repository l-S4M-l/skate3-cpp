// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/challenge_data.hpp"

#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/game_data.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <unordered_set>

namespace skate3::missions {
namespace sa = skate3::assets;
namespace {

constexpr std::uint64_t kChallenges = 0x8876E0B556740E36ull;
constexpr std::uint64_t kGlobalData = 0xA4F35B159D7432B5ull;
constexpr std::uint64_t kLocalData = 0x46A56ADDF284C381ull;
constexpr std::uint64_t kStateGraph = 0x3EACD8F6F7B31F63ull;
constexpr std::uint64_t kStates = 0x2DEE2B54D25C86C4ull;
constexpr std::uint64_t kHandlers = 0x038FA43A118377A5ull;
constexpr std::uint64_t kGraphStates = 0x3CB7BA2AFC9BDE42ull;   // challenge_stategraph -> challenge_states[]
constexpr std::uint64_t kStateHandlers = 0x810394ECEFE7E48Bull; // challenge_states -> challenge_messagehandlers[]
constexpr std::uint64_t kHandlerBlob = 0xC3CD4B4183274819ull;   // Attrib::Blob {size, offset} -> Lua chunk
constexpr std::uint64_t kLocalDataRef = 0xD7BB2B160CAF8ED6ull;  // challenges -> challenge_local_data

std::uint32_t be32(std::span<const std::uint8_t> b, std::size_t at) {
    if (at + 4 > b.size()) return 0;
    return (std::uint32_t{b[at]} << 24) | (std::uint32_t{b[at + 1]} << 16) | (std::uint32_t{b[at + 2]} << 8) | b[at + 3];
}
std::uint64_t be64(std::span<const std::uint8_t> b, std::size_t at) {
    return (std::uint64_t{be32(b, at)} << 32) | be32(b, at + 4);
}
float bef(std::span<const std::uint8_t> b, std::size_t at) {
    const auto u = be32(b, at);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
std::string heap_str(std::span<const std::uint8_t> heap, std::uint32_t p) {
    if (!p || p >= heap.size()) return {};
    const auto* s = reinterpret_cast<const char*>(heap.data() + p);
    return std::string(s, strnlen(s, heap.size() - p));
}

const sa::AttribValue* resolve(const sa::AttribDatabase& db, const sa::AttribCollection& c, std::uint64_t field) {
    try {
        if (const auto r = db.resolve_field(c, field)) return r->value;
    } catch (const std::exception&) {}
    return nullptr;
}

// A field's key from its name; a field whose name the game's data does not hold goes by its key, as the vault dumps show it
// ("Hash_<16 hex digits>", e.g. the challenge global data's Hash_0661A17AA0E5C774).
std::uint64_t field_key(std::string_view name) {
    if (name.size() == 21 && name.starts_with("Hash_") &&
        std::all_of(name.begin() + 5, name.end(), [](char ch) { return std::isxdigit(static_cast<unsigned char>(ch)) != 0; }))
        return std::stoull(std::string(name.substr(5)), nullptr, 16);
    return sa::attrib_hash64(name);
}

sa::AttribRefSpec refspec_of(std::span<const std::uint8_t> b) {
    sa::AttribRefSpec r;
    if (b.size() >= 24) { r.class_key = be64(b, 0); r.key = be64(b, 8); r.extra = be64(b, 16); }
    return r;
}

ChallengeValue challenge_value_at(const sa::AttribDatabase& db, const sa::AttribValue& v, int depth);

ChallengeValue scalar(const sa::AttribDatabase& db, const std::string& type, std::span<const std::uint8_t> b,
                      std::span<const std::uint8_t> heap, int depth) {
    const std::string_view t = type;
    if (t == "EA::Reflection::Text") return ChallengeValue::string(heap_str(heap, be32(b, 0)));
    if (t == "EA::Reflection::Bool") return ChallengeValue::boolean(!b.empty() && b[0] != 0);
    if (t == "EA::Reflection::Float") return ChallengeValue::number(bef(b, 0));
    if (t == "EA::Reflection::Int32") return ChallengeValue::number(static_cast<std::int32_t>(be32(b, 0)));
    if (t == "EA::Reflection::UInt32") return ChallengeValue::number(be32(b, 0));
    if (t == "EA::Reflection::Int16" && b.size() >= 2) return ChallengeValue::number(static_cast<std::int16_t>((b[0] << 8) | b[1]));
    if (t == "EA::Reflection::UInt16" && b.size() >= 2) return ChallengeValue::number((b[0] << 8) | b[1]);
    if (t == "EA::Reflection::Int8" && !b.empty()) return ChallengeValue::number(static_cast<std::int8_t>(b[0]));
    if (t == "EA::Reflection::UInt8" && !b.empty()) return ChallengeValue::number(b[0]);
    ChallengeValue o;
    o.kind = ChallengeValue::Kind::Opaque;
    o.s = type;
    o.raw.assign(b.begin(), b.end());
    if (t == "Sk8::Challenge::tTriggerVolumeInstanceID" && b.size() >= 16) {
        // {u64 handle, u64 trigger instance id}: the scripts compare it with message.VolumeID (TU3: a uint64 userdata with __eq).
        // HOST: the id as 16 hex digits (a Lua double cannot hold 64 bits), the same string the host puts in VolumeID.
        return ChallengeValue::string(challenge_volume_id(be64(b, 8)));
    }
    if (t == "Sk8::Challenge::tLocationID") {
        o.set("Locator", ChallengeValue::string(heap_str(heap, be32(b, 0))));
    } else if (t == "Attrib::RefSpec" || t == "AttribSysUtils::tVaultedRefSpec") {
        const auto r = refspec_of(b);
        o.key = r.key;
        o.set("Class", ChallengeValue::string(db.name(r.class_key)));
        o.set("Name", ChallengeValue::string(db.name(r.key)));
        // A referenced challenge_objective is indexed for its fields (self.Objectives[i].VisualIndicators.Count): TU3's binding
        // pushes the instance with the attrib accessors (cLuaStateManager::BindMetaTableAccessors 0x82D9EA10). One level deep.
        constexpr std::uint64_t kObjective = 0x59A34A6C5074F88Aull;
        if (r.class_key == kObjective && depth < 1)
            if (const auto* target = db.find_collection(r.class_key, r.key)) {
                try {
                    for (const auto& f : db.resolve_all(*target))
                        if (f.value) o.set(db.name(f.value->field), challenge_value_at(db, *f.value, depth + 1));
                } catch (const std::exception&) {}
            }
    } else if (t.starts_with("Attrib::Gen::ClassRefSpec_") && b.size() >= 8) {
        o.key = be64(b, 0);
        o.set("Name", ChallengeValue::string(db.name(o.key)));
    } else if ((t == "Sk8::Challenge::tObjectiveDefinition" || t == "LuaState::tCompiledLua") && b.size() >= 12) {
        o.set("Source", ChallengeValue::string(heap_str(heap, be32(b, 0))));
        if (b.size() >= 20) {
            o.set("Text12", ChallengeValue::string(heap_str(heap, be32(b, 12))));
            o.set("Text16", ChallengeValue::string(heap_str(heap, be32(b, 16))));
        }
    } else if (t == "Sk8::Challenge::tVisualEditorData" && b.size() >= 28) {
        o.set("Locator", ChallengeValue::string(heap_str(heap, be32(b, 24)))); // TU3 AddVisualIndicator 0x82D4F7C4 reads +0x18
    } else if (t == "Sk8::tNISPlaybackDefinition" && b.size() >= 6) {
        // NISManager::RunBasicNISDefinition 0x8285EE18 / ModuleNIS::EnterNISUsingDefinition 0x828490C8 (research/PARTY_PLAY.md 8): +0
        // SceneName (Text), +4 IgnoreTeleportToLastBreadcrumb, +5 UseLocationOverride, +0x10 / +0x20 the override's Position / Direction.
        o.set("SceneName", ChallengeValue::string(heap_str(heap, be32(b, 0))));
        o.set("IgnoreTeleportToLastBreadcrumb", ChallengeValue::boolean(b[4] != 0));
        o.set("UseLocationOverride", ChallengeValue::boolean(b[5] != 0));
    } else if (t == "Sk8::Challenge::tChallengePresentationEvent" && b.size() >= 12) {
        // cChallengePresentationGroup::AddPresentationEvent 0x82DBB458: {u32 eChallengePresentationEventType, Text param1, Text param2, flags}
        o.set("Type", ChallengeValue::number(be32(b, 0)));
        o.set("Param1", ChallengeValue::string(heap_str(heap, be32(b, 4))));
        o.set("Param2", ChallengeValue::string(heap_str(heap, be32(b, 8))));
    }
    return o;
}

} // namespace

std::string challenge_volume_id(std::uint64_t id) {
    char b[20];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(id));
    return b;
}

namespace {
ChallengeValue challenge_value_at(const sa::AttribDatabase& db, const sa::AttribValue& v, int depth) {
    const std::string type = db.name(v.type);
    if (v.array) {
        // TU3 LuaAttribArrayInfoMetaTable__index 0x82D9EF00: .Count and [1..Count]
        ChallengeValue t = ChallengeValue::table();
        for (const auto& item : v.array->items) t.items.push_back(scalar(db, type, item, v.heap, depth));
        t.set("Count", ChallengeValue::number(static_cast<double>(t.items.size())));
        return t;
    }
    return scalar(db, type, v.raw, v.heap, depth);
}
} // namespace

ChallengeValue challenge_value_from_attrib(const sa::AttribDatabase& db, const sa::AttribValue& v) {
    return challenge_value_at(db, v, 0);
}

ChallengeDatabase::ChallengeDatabase(const std::filesystem::path& db_big, const std::vector<std::filesystem::path>& dlc_bigs) {
    db_ = std::make_unique<sa::AttribDatabase>(sa::load_attrib_database(db_big));
    const auto add_challenge_vaults = [&](const std::filesystem::path& path) {
        const sa::BigArchive big(path);
        for (const auto& e : big.entries()) {
            std::string lower = e.path;
            for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (!lower.starts_with("data/db/") || !lower.ends_with(".vlt") || lower.find("skaterschema") != std::string::npos) continue;
            if (lower.find("/challenge") == std::string::npos && lower.find("dlc_") == std::string::npos) continue;
            const auto* bin = big.find(e.path.substr(0, e.path.size() - 4) + ".bin");
            if (!bin) continue;
            try {
                db_->add_collections(big.read(e), big.read(*bin));
            } catch (const std::exception& x) {
                warnings_.push_back(e.path + ": " + x.what());
            }
        }
    };
    add_challenge_vaults(db_big);
    source_ends_.push_back(db_->collections().size());
    for (const auto& p : dlc_bigs) {
        try { add_challenge_vaults(p); } catch (const std::exception& x) { warnings_.push_back(p.string() + ": " + x.what()); }
        source_ends_.push_back(db_->collections().size());
    }
}

ChallengeDatabase::~ChallengeDatabase() = default;

std::optional<ChallengeDatabase::Challenge> ChallengeDatabase::challenge(std::string_view name) const {
    const auto key = sa::attrib_hash64(name);
    const auto* c = db_->find_collection(kChallenges, key);
    if (!c) return std::nullopt;
    Challenge out;
    out.name = std::string(name);
    out.key = key;
    if (const auto* g = resolve(*db_, *c, sa::attrib_hash64("StateGraph"))) { out.graph_key = refspec_of(g->raw).key; out.graph = db_->name(out.graph_key); }
    if (const auto* gd = db_->find_collection(kGlobalData, key)) {
        if (const auto* v = resolve(*db_, *gd, sa::attrib_hash64("Title"))) out.title_id = heap_str(v->heap, be32(v->raw, 0));
        if (const auto* v = resolve(*db_, *gd, sa::attrib_hash64("ChallengeType"))) out.type = static_cast<int>(be32(v->raw, 0));
        if (const auto* v = resolve(*db_, *gd, sa::attrib_hash64("Location"))) out.start_locator = heap_str(v->heap, be32(v->raw, 0));
        if (const auto* v = resolve(*db_, *gd, sa::attrib_hash64("World"))) { out.world_key = be64(v->raw, 0); out.world = db_->name(out.world_key); }
    }
    return out;
}

std::vector<ChallengeDatabase::Challenge> ChallengeDatabase::challenges() const {
    std::vector<Challenge> out;
    std::unordered_set<std::uint64_t> seen;
    const auto& all = db_->collections();
    for (std::size_t i = 0; i < all.size(); ++i) {
        const auto& c = all[i];
        if (c.class_key != kChallenges || !seen.insert(c.key).second) continue;
        const auto name = db_->name(c.key);
        if (name.empty()) continue;
        if (auto ch = challenge(name); ch && ch->key == c.key) { // an unnamed key's hex name hashes elsewhere
            ch->source = static_cast<int>(std::upper_bound(source_ends_.begin(), source_ends_.end(), i) - source_ends_.begin());
            out.push_back(std::move(*ch));
        }
    }
    return out;
}

ChallengeGraphCode ChallengeDatabase::graph(const Challenge& ch) const {
    const auto* g = db_->find_collection(kStateGraph, ch.graph_key);
    if (!g) throw std::runtime_error("challenge_stategraph " + ch.graph + " not in db.big");
    ChallengeGraphCode out;
    out.name = ch.graph;
    const auto* states = resolve(*db_, *g, kGraphStates);
    if (!states || !states->array) throw std::runtime_error("challenge_stategraph " + ch.graph + " has no states");
    for (const auto& item : states->array->items) {
        const auto ref = refspec_of(item);
        const auto* s = db_->find_collection(kStates, ref.key);
        if (!s) throw std::runtime_error("challenge state " + db_->name(ref.key) + " missing");
        ChallengeStateCode state;
        if (const auto* n = resolve(*db_, *s, sa::attrib_hash64("Name"))) state.name = heap_str(n->heap, be32(n->raw, 0));
        if (const auto* hs = resolve(*db_, *s, kStateHandlers); hs && hs->array) {
            for (const auto& hitem : hs->array->items) {
                const auto href = refspec_of(hitem);
                const auto* h = db_->find_collection(kHandlers, href.key);
                if (!h) throw std::runtime_error("challenge handler " + db_->name(href.key) + " missing");
                ChallengeHandlerCode handler;
                handler.key = href.key;
                if (const auto* n = resolve(*db_, *h, sa::attrib_hash64("Name"))) handler.message = heap_str(n->heap, be32(n->raw, 0));
                const auto* blob = resolve(*db_, *h, kHandlerBlob);
                if (!blob) continue;
                const auto size = be32(blob->raw, 0), offset = be32(blob->raw, 4);
                if (!size || offset + size > blob->heap.size()) throw std::runtime_error("handler blob outside its vault: " + db_->name(href.key));
                handler.bytecode.assign(blob->heap.begin() + offset, blob->heap.begin() + offset + size);
                state.handlers.push_back(std::move(handler));
            }
        }
        out.states.push_back(std::move(state));
    }
    return out;
}

namespace {
class AttribProvider final : public ChallengeDataProvider {
public:
    AttribProvider(const sa::AttribDatabase& db, std::vector<const sa::AttribCollection*> sources) : db_(db), sources_(std::move(sources)) {}
    std::optional<ChallengeValue> field(std::string_view name) const override {
        const auto key = field_key(name);
        for (const auto* c : sources_)
            if (const auto* v = resolve(db_, *c, key)) return challenge_value_from_attrib(db_, *v);
        // A field of the class that no collection in the chain sets reads as the type's default (an empty array has Count 0):
        // the accessor binds by schema field. INFERRED from the graphs (1up reads self.VisualIndicators.Count on challenges
        // whose local data has none).
        for (const auto* c : sources_) {
            const auto* cls = db_.find_class(c->class_key);
            const auto* def = cls ? cls->field(key) : nullptr;
            if (!def) continue;
            if (def->is_array()) {
                ChallengeValue t = ChallengeValue::table();
                t.set("Count", ChallengeValue::number(0));
                return t;
            }
            const std::vector<std::uint8_t> zero(std::max<std::size_t>(def->size, 32), 0);
            return scalar(db_, db_.name(def->type), zero, {}, 0);
        }
        return std::nullopt;
    }
private:
    const sa::AttribDatabase& db_;
    std::vector<const sa::AttribCollection*> sources_;
};
} // namespace

std::shared_ptr<const ChallengeDataProvider> ChallengeDatabase::data(const Challenge& ch) const {
    std::vector<const sa::AttribCollection*> sources;
    if (const auto* c = db_->find_collection(kChallenges, ch.key)) {
        if (const auto* l = resolve(*db_, *c, kLocalDataRef)) {
            const auto r = refspec_of(l->raw);
            if (const auto* ld = db_->find_collection(kLocalData, r.key)) sources.push_back(ld);
        }
        if (const auto* gd = db_->find_collection(kGlobalData, ch.key)) sources.push_back(gd);
        sources.push_back(c);
    }
    return std::make_shared<AttribProvider>(*db_, std::move(sources));
}

std::optional<ChallengeValue> ChallengeDatabase::set_field(const Challenge& ch, std::string_view field) const {
    const auto key = field_key(field);
    if (const auto* c = db_->find_collection(kChallenges, ch.key)) {
        std::vector<const sa::AttribCollection*> sources; // data()'s order: local data, global data, the challenge
        if (const auto* l = resolve(*db_, *c, kLocalDataRef))
            if (const auto* ld = db_->find_collection(kLocalData, refspec_of(l->raw).key)) sources.push_back(ld);
        if (const auto* gd = db_->find_collection(kGlobalData, ch.key)) sources.push_back(gd);
        sources.push_back(c);
        for (const auto* s : sources)
            if (const auto* v = resolve(*db_, *s, key)) return challenge_value_from_attrib(*db_, *v);
    }
    return std::nullopt;
}

std::string ChallengeDatabase::field_type(const Challenge& ch, std::string_view field) const {
    const auto key = field_key(field);
    for (const auto cls : {kLocalData, kGlobalData, kChallenges}) {
        const sa::AttribCollection* c = nullptr;
        if (cls == kLocalData) {
            if (const auto* x = db_->find_collection(kChallenges, ch.key))
                if (const auto* l = resolve(*db_, *x, kLocalDataRef)) c = db_->find_collection(kLocalData, refspec_of(l->raw).key);
        } else {
            c = db_->find_collection(cls, ch.key);
        }
        if (!c) continue;
        if (const auto* v = resolve(*db_, *c, key)) return db_->name(v->type) + (v->array ? "[]" : "");
    }
    return {};
}

} // namespace skate3::missions
