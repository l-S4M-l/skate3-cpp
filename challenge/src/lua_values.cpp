// SPDX-License-Identifier: GPL-3.0-only
#include "lua_values.hpp"
extern "C" {
#include "lauxlib.h"
#include "lua.h"
}
#include <bit>
#include <cstring>
#include <unordered_map>

namespace skate3::challenge {
namespace {
using Ref = assets::ChallengeDb::Ref;

constexpr const char* kSelfMeta = "MultiDataProviderMetaTable";
constexpr const char* kArrayMeta = "LuaAttribArrayInfoMetaTable";
constexpr const char* kRefMeta = "RefSpecMetaTable";
constexpr const char* kU64Meta = "uint64_tMetaTable";

struct SelfData { Activity* activity; };
struct ArrayData {
    const assets::AttribValue* value; // nullptr: the attribute is absent (Count 0)
    const assets::AttribFieldDef* def;
    const assets::AttribDatabase* db;
    const assets::AttribCollection* collection;
    const std::string* vault;
};
struct RefData {
    std::uint64_t class_key, key;
    const assets::AttribDatabase* db;
    const assets::AttribCollection* collection; // nullptr: the reference does not resolve
    const std::string* vault;
};

// How cLuaAttributes::BuildAttributeTypeTable 0x82D9D100 pushes each compiled attrib type (matched by type NAME there, by
// the name's hash here). A type that is not in TU3's tables gives nil.
enum class Kind { none, f32, f64, i8, i16, i32, u8, u16, u32, i64, u64, chr, boolean, text, refspec, class_ref, enumeration, volume_id, structure };
struct TypeRule { Kind kind; std::uint64_t class_key; };

const std::unordered_map<std::uint64_t, TypeRule>& type_rules() {
    static const auto rules = [] {
        std::unordered_map<std::uint64_t, TypeRule> map;
        const auto add = [&](std::string_view name, Kind kind, std::uint64_t class_key = 0) { map[assets::attrib_hash64(name)] = {kind, class_key}; };
        add("EA::Reflection::Float", Kind::f32);
        add("EA::Reflection::Double", Kind::f64);
        add("EA::Reflection::Int8", Kind::i8);
        add("EA::Reflection::Int16", Kind::i16);
        add("EA::Reflection::Int32", Kind::i32);
        add("EA::Reflection::UInt8", Kind::u8);
        add("EA::Reflection::UInt16", Kind::u16);
        add("EA::Reflection::UInt32", Kind::u32);
        add("EA::Reflection::Int64", Kind::i64);
        add("EA::Reflection::UInt64", Kind::u64);
        add("EA::Reflection::Char", Kind::chr);
        add("EA::Reflection::Bool", Kind::boolean);
        add("EA::Reflection::Text", Kind::text);
        add("Attrib::RefSpec", Kind::refspec);
        add("AttribSysUtils::tVaultedRefSpec", Kind::refspec);
        // types stored as RefSpecs (accessor 0x8283A748)
        for (const char* name : {"tContestRoundDefinition", "tOneUpObjectSelectorDefinition", "tRaceHeatDefinition", "tRaceLegDefinition", "tRaceBranchDefinition",
                                 "tRaceGroupDefinition", "tRaceGateDefinition", "tRaceMusicPaceDefinition"})
            add(std::string("Sk8::Challenge::") + name, Kind::refspec);
        add("Attrib::Gen::ClassRefSpec_challenges", Kind::class_ref, 0x8876E0B556740E36ull); // 0x8283A880
        add("Attrib::Gen::ClassRefSpec_world", Kind::class_ref, 0xBC69C54E6E102D88ull);      // 0x8283A800
        // enums of the game table (accessor 0x82DA0CB8: the int32 value)
        for (const char* name : {"ChallengePrereq::eChallengeLevel", "Sk8::Challenge::eSk8ChallengeIndicators", "Sk8::Challenge::eContestType",
                                 "Sk8::Challenge::eFreeskateType", "Sk8::Challenge::eFreeskateAccumulationType", "Sk8::Challenge::eFreeskateSurvivalType",
                                 "Sk8::Challenge::eChallengeTypes", "Sk8::Challenge::eGlobalType", "Sk8::Challenge::eRaceType", "Sk8::Challenge::eRaceGateAudio",
                                 "Sk8::Challenge::eRaceMusicProgress", "Sk8::Challenge::eRunType", "Sk8::Score::ETrickType", "Sk8::Scene::eSceneType",
                                 "Sk8::Scene::eNISChallengeNotification", "Sk8::BE::ObjectiveType", "WorldPainter::eLayerID"})
            add(name, Kind::enumeration);
        add("Sk8::Challenge::tTriggerVolumeInstanceID", Kind::volume_id); // 0x8283A640: uint64 from the element's dwords +8, +12
        // struct types: a pointer to the element (accessors 0x8283A798 / 0x8283A698)
        for (const char* name : {"Sk8::Challenge::tLocationID", "Sk8::Challenge::tWorldLocationID", "Sk8::Challenge::tTrickSequenceInfo",
                                 "Sk8::Challenge::tTrickTypeBonus", "Sk8::PointNegGraphData4", "Sk8::PointNegGraphData8", "Sk8::PointNegGraphData16",
                                 "Sk8::Challenge::tFollowTheLeaderWarningInfo", "Sk8::Challenge::tRoundPaths", "Sk8::Challenge::tSpeechInfo",
                                 "Sk8::Challenge::tOwnSpotSpeechInfo", "Sk8::Challenge::tContestCalloutDefinition", "Sk8::Challenge::tVisualEditorData",
                                 "Sk8::Challenge::tSplineBankObject", "Sk8::Challenge::tHighlightDefinition", "Sk8::BE::tUnlockableItemInfo",
                                 "Sk8::tNISPlaybackDefinition", "Sk8::Challenge::cChallengePresentationGroup", "Sk8::Challenge::tChallengePresentationEvent",
                                 "Sk8::Challenge::tLargeCrowd", "Sk8::Challenge::tRequiredChallengeHull", "Sk8::Challenge::tSpectatorSpawnInfo"})
            add(name, Kind::structure);
        return map;
    }();
    return rules;
}
TypeRule rule_of(std::uint64_t type) {
    const auto& rules = type_rules();
    const auto it = rules.find(type);
    return it == rules.end() ? TypeRule{Kind::none, 0} : it->second;
}

std::uint32_t be32(std::span<const std::uint8_t> s, std::size_t at) {
    return at + 4 <= s.size() ? std::uint32_t(s[at]) << 24 | std::uint32_t(s[at + 1]) << 16 | std::uint32_t(s[at + 2]) << 8 | s[at + 3] : 0;
}
std::uint64_t be64(std::span<const std::uint8_t> s, std::size_t at) { return std::uint64_t(be32(s, at)) << 32 | be32(s, at + 4); }
std::uint16_t be16(std::span<const std::uint8_t> s, std::size_t at) { return at + 2 <= s.size() ? std::uint16_t(s[at] << 8 | s[at + 1]) : 0; }

// The userdata at `index` when it carries the named metatable (no Lua error when it does not).
void* test_udata(lua_State* L, int index, const char* meta) {
    void* data = lua_touserdata(L, index);
    if (!data || lua_islightuserdata(L, index) || !lua_getmetatable(L, index)) return nullptr;
    lua_getfield(L, LUA_REGISTRYINDEX, meta);
    const bool same = lua_rawequal(L, -1, -2) != 0;
    lua_pop(L, 2);
    return same ? data : nullptr;
}
template <typename T> T* new_udata(lua_State* L, const char* meta) {
    auto* data = static_cast<T*>(lua_newuserdata(L, sizeof(T)));
    luaL_getmetatable(L, meta);
    lua_setmetatable(L, -2);
    return data;
}
LuaValues* values_of(lua_State* L) { return static_cast<LuaValues*>(lua_touserdata(L, lua_upvalueindex(1))); }
int self_index_thunk(lua_State* L) { return values_of(L)->self_index(L); }
int array_index_thunk(lua_State* L) { return values_of(L)->array_index(L); }
int ref_index_thunk(lua_State* L) { return values_of(L)->ref_index(L); }
} // namespace

void LuaValues::install(lua_State* L) {
    const auto metatable = [&](const char* name, lua_CFunction index) {
        luaL_newmetatable(L, name);
        if (index) {
            lua_pushlightuserdata(L, this);
            lua_pushcclosure(L, index, 1);
            lua_setfield(L, -2, "__index");
        }
        lua_pop(L, 1);
    };
    metatable(kSelfMeta, self_index_thunk);
    metatable(kArrayMeta, array_index_thunk);
    metatable(kRefMeta, ref_index_thunk);
    metatable(kU64Meta, nullptr); // sub_82925428
    // INFERRED: equality by value. The retail scripts compare these ids with `==` everywhere (`message.VolumeID ==
    // self.FTLEndVolume`, `== SplitTimeTriggers[i]`, activity keys); two userdata are only equal in Lua 5.1 through a shared
    // `__eq`, so TU3's metatable has one (its body is not traced).
    luaL_getmetatable(L, kU64Meta);
    lua_pushcfunction(L, [](lua_State* state) -> int {
        const auto* a = static_cast<const std::uint64_t*>(lua_touserdata(state, 1));
        const auto* b = static_cast<const std::uint64_t*>(lua_touserdata(state, 2));
        lua_pushboolean(state, a && b && *a == *b);
        return 1;
    });
    lua_setfield(L, -2, "__eq");
    lua_pop(L, 1);
}

void LuaValues::push_self(lua_State* L, Activity& activity) { new_udata<SelfData>(L, kSelfMeta)->activity = &activity; }

void LuaValues::push_u64(lua_State* L, std::uint64_t value) { *new_udata<std::uint64_t>(L, kU64Meta) = value; }

std::optional<std::uint64_t> LuaValues::to_u64(lua_State* L, int index) {
    if (const auto* data = static_cast<const std::uint64_t*>(test_udata(L, index, kU64Meta))) return *data;
    return std::nullopt;
}

Activity* LuaValues::to_activity(lua_State* L, int index) {
    const auto* data = static_cast<const SelfData*>(test_udata(L, index, kSelfMeta));
    return data ? data->activity : nullptr;
}

Ref LuaValues::to_ref(lua_State* L, int index) {
    const auto* data = static_cast<const RefData*>(test_udata(L, index, kRefMeta));
    if (!data || !data->collection) return {};
    return Ref{data->db, data->collection, *data->vault};
}

Runtime::Element LuaValues::element(const void* pointer) const {
    const auto it = elements_.find(pointer);
    return it == elements_.end() ? Runtime::Element{} : it->second;
}

void LuaValues::push_ref(lua_State* L, std::uint64_t class_key, std::uint64_t key, const Ref& target) {
    auto* data = new_udata<RefData>(L, kRefMeta);
    data->class_key = class_key;
    data->key = key;
    data->db = target.db;
    data->collection = target.collection;
    data->vault = intern(target.vault);
}

void LuaValues::push_default(lua_State* L, const assets::AttribFieldDef& def) {
    // A field the class defines but no collection of the chain holds. INFERRED from the accessors' null-element path (they
    // read a zero dummy): numbers 0, booleans false, text nil; an array has Count 0; anything else nil.
    if (def.is_array()) {
        auto* data = new_udata<ArrayData>(L, kArrayMeta);
        *data = ArrayData{nullptr, &def, nullptr, nullptr, intern({})};
        return;
    }
    switch (rule_of(def.type).kind) {
    case Kind::f32: case Kind::f64: case Kind::i8: case Kind::i16: case Kind::i32: case Kind::u8: case Kind::u16: case Kind::u32: case Kind::i64: case Kind::u64:
    case Kind::enumeration:
        lua_pushnumber(L, 0);
        break;
    case Kind::boolean:
        lua_pushboolean(L, 0);
        break;
    default:
        lua_pushnil(L);
    }
}

void LuaValues::push_attribute(lua_State* L, const Ref& owner, const assets::AttribValue& value, int element) {
    if (value.array && element < 0) {
        auto* data = new_udata<ArrayData>(L, kArrayMeta);
        *data = ArrayData{&value, value.def, owner.db, owner.collection, intern(owner.vault)};
        return;
    }
    static const std::uint8_t zeros[64]{};
    std::span<const std::uint8_t> raw = value.raw;
    if (value.array) {
        // An element past the count reads a zero dummy in TU3 (GetElementPointer == NULL), not an error.
        raw = element < static_cast<int>(value.array->items.size()) ? value.array->items[static_cast<std::size_t>(element)] : std::span<const std::uint8_t>(zeros);
    }
    const auto rule = rule_of(value.type);
    switch (rule.kind) {
    case Kind::f32: lua_pushnumber(L, std::bit_cast<float>(be32(raw, 0))); break;
    case Kind::f64: lua_pushnumber(L, static_cast<lua_Number>(std::bit_cast<double>(be64(raw, 0)))); break;
    case Kind::i8: lua_pushnumber(L, static_cast<lua_Number>(static_cast<std::int8_t>(raw.empty() ? 0 : raw[0]))); break;
    case Kind::u8: lua_pushnumber(L, static_cast<lua_Number>(raw.empty() ? 0 : raw[0])); break;
    case Kind::i16: lua_pushnumber(L, static_cast<lua_Number>(static_cast<std::int16_t>(be16(raw, 0)))); break;
    case Kind::u16: lua_pushnumber(L, static_cast<lua_Number>(be16(raw, 0))); break;
    case Kind::i32: case Kind::enumeration: lua_pushnumber(L, static_cast<lua_Number>(static_cast<std::int32_t>(be32(raw, 0)))); break;
    case Kind::u32: lua_pushnumber(L, static_cast<lua_Number>(be32(raw, 0))); break;
    case Kind::i64: lua_pushnumber(L, static_cast<lua_Number>(static_cast<double>(static_cast<std::int64_t>(be64(raw, 0))))); break;
    case Kind::u64: lua_pushnumber(L, static_cast<lua_Number>(static_cast<double>(be64(raw, 0)))); break;
    case Kind::chr: {
        const char c = raw.empty() ? '\0' : static_cast<char>(raw[0]);
        lua_pushlstring(L, &c, 1);
        break;
    }
    case Kind::boolean: lua_pushboolean(L, !raw.empty() && raw[0] != 0); break;
    case Kind::text: {
        const auto pointer = be32(raw, 0);
        if (!pointer || pointer >= value.heap.size()) {
            lua_pushnil(L);
            break;
        }
        const auto text = value.heap_string(pointer);
        lua_pushlstring(L, text.data(), text.size());
        break;
    }
    case Kind::refspec:
        push_ref(L, be64(raw, 0), be64(raw, 8), runtime_.db().follow(owner, raw, value.heap));
        break;
    case Kind::class_ref: {
        // the element is the collection key; the class is fixed by the type
        const auto key = be64(raw, 0);
        Ref target;
        if (key) {
            if (rule.class_key == 0x8876E0B556740E36ull) {
                for (const auto& bank : challenge_banks(runtime_.db()))
                    if ((target = runtime_.db().find(bank, rule.class_key, key))) break;
            } else {
                std::uint8_t spec[24]{};
                for (int i = 0; i < 8; ++i) {
                    spec[i] = static_cast<std::uint8_t>(rule.class_key >> (56 - 8 * i));
                    spec[8 + i] = static_cast<std::uint8_t>(key >> (56 - 8 * i));
                }
                target = runtime_.db().follow(owner, spec, value.heap);
            }
        }
        push_ref(L, rule.class_key, key, target);
        break;
    }
    case Kind::volume_id:
        push_u64(L, std::uint64_t(be32(raw, 8)) << 32 | be32(raw, 12));
        break;
    case Kind::structure:
        if (raw.data() != zeros) elements_[raw.data()] = Runtime::Element{raw, value.heap};
        lua_pushlightuserdata(L, raw.data() == zeros ? nullptr : const_cast<std::uint8_t*>(raw.data()));
        break;
    default:
        lua_pushnil(L);
    }
}

void LuaValues::push_field(lua_State* L, const Ref& container, std::uint64_t key, const assets::AttribFieldDef& def) {
    Ref owner;
    if (const auto* value = runtime_.db().field(container, key, &owner)) push_attribute(L, owner, *value, -1);
    else push_default(L, def);
}

// MultiDataProviderMetaTable__index 0x82D9ED98: hash the name; the first container whose CLASS defines the field supplies it.
int LuaValues::self_index(lua_State* L) {
    const auto* data = static_cast<const SelfData*>(test_udata(L, 1, kSelfMeta));
    if (!data || !data->activity || lua_type(L, 2) != LUA_TSTRING) {
        lua_pushnil(L);
        return 1;
    }
    std::size_t length = 0;
    const char* name = lua_tolstring(L, 2, &length);
    const auto key = assets::attrib_hash64(std::string_view(name, length));
    const auto& records = data->activity->records;
    for (const auto* container : {&records.definition, &records.global_data, &records.local_data}) {
        if (!*container) continue;
        const auto* cls = container->db->find_class(container->collection->class_key);
        const auto* def = cls ? cls->field(key) : nullptr;
        if (!def) continue;
        push_field(L, *container, key, *def);
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

// LuaAttribArrayInfoMetaTable__index 0x82D9EF00: number n -> element n - 1; "Count" -> the count; another string -> the key.
int LuaValues::array_index(lua_State* L) {
    const auto* data = static_cast<const ArrayData*>(test_udata(L, 1, kArrayMeta));
    if (!data) {
        lua_pushnil(L);
        return 1;
    }
    if (lua_type(L, 2) == LUA_TNUMBER) {
        const int element = static_cast<int>(lua_tonumber(L, 2)) - 1;
        if (!data->value || element < 0) {
            lua_pushnil(L);
            return 1;
        }
        push_attribute(L, Ref{data->db, data->collection, *data->vault}, *data->value, element);
        return 1;
    }
    if (lua_type(L, 2) == LUA_TSTRING && std::strcmp(lua_tostring(L, 2), "Count") == 0) {
        lua_pushnumber(L, static_cast<lua_Number>(data->value && data->value->array ? data->value->array->count : 0));
        return 1;
    }
    lua_pushvalue(L, 2);
    return 1;
}

// RefSpecMetaTable __index sub_82D9F0B8: ClassKey / CollectionKey / IsDynamic, else an attribute of the referenced collection.
int LuaValues::ref_index(lua_State* L) {
    const auto* data = static_cast<const RefData*>(test_udata(L, 1, kRefMeta));
    if (!data || lua_type(L, 2) != LUA_TSTRING) {
        lua_pushnil(L);
        return 1;
    }
    std::size_t length = 0;
    const char* text = lua_tolstring(L, 2, &length);
    const std::string_view name(text, length);
    if (name == "ClassKey") { push_u64(L, data->class_key); return 1; }
    if (name == "CollectionKey") { push_u64(L, data->key); return 1; }
    if (name == "IsDynamic") { lua_pushboolean(L, 0); return 1; }
    if (!data->collection) {
        lua_pushnil(L);
        return 1;
    }
    const auto key = assets::attrib_hash64(name);
    const auto* cls = data->db->find_class(data->collection->class_key);
    const auto* def = cls ? cls->field(key) : nullptr;
    if (!def) {
        lua_pushnil(L);
        return 1;
    }
    push_field(L, Ref{data->db, data->collection, *data->vault}, key, *def);
    return 1;
}

} // namespace skate3::challenge
