// SPDX-License-Identifier: GPL-3.0-only
// The Lua values the challenge scripts see for attrib data: `self` (MultiDataProviderMetaTable), attribute arrays
// (LuaAttribArrayInfoMetaTable), references (RefSpecMetaTable) and 64-bit ids (uint64_tMetaTable), converted as TU3's
// cLuaAttributes does (research/CAREER_STORY.md section 3; trace notes "self data providers").
#pragma once
#include "skate3/challenge/runtime.hpp"
#include <map>
#include <optional>
#include <set>
#include <string>

struct lua_State;

namespace skate3::challenge {

class LuaValues {
public:
    explicit LuaValues(Runtime& runtime) : runtime_(runtime) {}
    void install(lua_State* L);
    void push_self(lua_State* L, Activity& activity);
    void push_attribute(lua_State* L, const assets::ChallengeDb::Ref& owner, const assets::AttribValue& value, int element);
    Runtime::Element element(const void* pointer) const;

    static void push_u64(lua_State* L, std::uint64_t value);
    static std::optional<std::uint64_t> to_u64(lua_State* L, int index);
    static Activity* to_activity(lua_State* L, int index);
    static assets::ChallengeDb::Ref to_ref(lua_State* L, int index);

    // internal (metamethods)
    int self_index(lua_State* L);
    int array_index(lua_State* L);
    int ref_index(lua_State* L);

private:
    Runtime& runtime_;
    std::set<std::string> vaults_;                       // interned vault paths (userdata hold pointers to them)
    std::map<const void*, Runtime::Element> elements_;   // struct elements handed out as lightuserdata
    const std::string* intern(const std::string& vault) { return &*vaults_.insert(vault).first; }
    void push_ref(lua_State* L, std::uint64_t class_key, std::uint64_t key, const assets::ChallengeDb::Ref& target);
    void push_field(lua_State* L, const assets::ChallengeDb::Ref& container, std::uint64_t key, const assets::AttribFieldDef& def);
    void push_default(lua_State* L, const assets::AttribFieldDef& def);
};

} // namespace skate3::challenge
