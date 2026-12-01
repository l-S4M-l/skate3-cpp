// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/challenge_runtime.hpp"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace skate3::missions {
namespace {

// ---------------------------------------------------------------- TU3 chunk -> host chunk
class ChunkReader {
public:
    explicit ChunkReader(std::span<const std::uint8_t> d) : d_(d) {}
    void header() {
        if (d_.size() < 12 || std::memcmp(d_.data(), "\x1bLua\x51\x00", 6) != 0) throw std::runtime_error("not a Lua 5.1 chunk");
        little_ = d_[6] != 0;
        int_ = d_[7]; size_t_ = d_[8]; instr_ = d_[9]; number_ = d_[10]; integral_ = d_[11] != 0;
        if ((int_ != 4 && int_ != 8) || (size_t_ != 4 && size_t_ != 8) || instr_ != 4 || (number_ != 4 && number_ != 8) || integral_)
            throw std::runtime_error("unsupported Lua chunk word sizes");
        pos_ = 12;
    }
    std::uint64_t word(std::size_t n) {
        need(n);
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint64_t b = d_[pos_ + i];
            v |= little_ ? b << (8 * i) : b << (8 * (n - 1 - i));
        }
        pos_ += n;
        return v;
    }
    std::uint8_t byte() { need(1); return d_[pos_++]; }
    std::span<const std::uint8_t> bytes(std::size_t n) { need(n); auto s = d_.subspan(pos_, n); pos_ += n; return s; }
    std::int64_t integer() { const auto v = word(int_); return int_ == 4 ? static_cast<std::int32_t>(v) : static_cast<std::int64_t>(v); }
    std::uint64_t size() { return word(size_t_); }
    double number() {
        const auto v = word(number_);
        if (number_ == 4) { std::uint32_t u = static_cast<std::uint32_t>(v); float f; std::memcpy(&f, &u, 4); return f; }
        double x; std::memcpy(&x, &v, 8); return x;
    }
    std::uint32_t instruction() { return static_cast<std::uint32_t>(word(4)); }
    bool done() const { return pos_ == d_.size(); }
private:
    void need(std::size_t n) const { if (pos_ + n > d_.size()) throw std::runtime_error("truncated Lua chunk"); }
    std::span<const std::uint8_t> d_;
    std::size_t pos_ = 0;
    bool little_ = true, integral_ = false;
    std::size_t int_ = 4, size_t_ = 4, instr_ = 4, number_ = 4;
};

class ChunkWriter {
public:
    std::vector<std::uint8_t> out;
    template <class T> void put(T v) { const auto* p = reinterpret_cast<const std::uint8_t*>(&v); out.insert(out.end(), p, p + sizeof(T)); }
    void bytes(std::span<const std::uint8_t> s) { out.insert(out.end(), s.begin(), s.end()); }
};

void copy_string(ChunkReader& in, ChunkWriter& out) {
    const auto n = in.size();
    out.put<std::size_t>(static_cast<std::size_t>(n));
    if (n) out.bytes(in.bytes(static_cast<std::size_t>(n)));
}

void copy_function(ChunkReader& in, ChunkWriter& out, int depth) {
    if (depth > 64) throw std::runtime_error("Lua chunk nests too deep");
    copy_string(in, out);                              // source
    out.put<int>(static_cast<int>(in.integer()));      // linedefined
    out.put<int>(static_cast<int>(in.integer()));      // lastlinedefined
    for (int i = 0; i < 4; ++i) out.put<std::uint8_t>(in.byte()); // nups, numparams, is_vararg, maxstacksize
    const auto ncode = in.integer();
    out.put<int>(static_cast<int>(ncode));
    for (std::int64_t i = 0; i < ncode; ++i) out.put<std::uint32_t>(in.instruction());
    const auto nk = in.integer();
    out.put<int>(static_cast<int>(nk));
    for (std::int64_t i = 0; i < nk; ++i) {
        const auto t = in.byte();
        out.put<std::uint8_t>(t);
        switch (t) {
        case LUA_TNIL: break;
        case LUA_TBOOLEAN: out.put<std::uint8_t>(in.byte()); break;
        case LUA_TNUMBER: out.put<lua_Number>(static_cast<lua_Number>(in.number())); break;
        case LUA_TSTRING: copy_string(in, out); break;
        default: throw std::runtime_error("bad Lua constant type");
        }
    }
    const auto np = in.integer();
    out.put<int>(static_cast<int>(np));
    for (std::int64_t i = 0; i < np; ++i) copy_function(in, out, depth + 1);
    const auto nline = in.integer();
    out.put<int>(static_cast<int>(nline));
    for (std::int64_t i = 0; i < nline; ++i) out.put<int>(static_cast<int>(in.integer()));
    const auto nloc = in.integer();
    out.put<int>(static_cast<int>(nloc));
    for (std::int64_t i = 0; i < nloc; ++i) {
        copy_string(in, out);
        out.put<int>(static_cast<int>(in.integer()));
        out.put<int>(static_cast<int>(in.integer()));
    }
    const auto nup = in.integer();
    out.put<int>(static_cast<int>(nup));
    for (std::int64_t i = 0; i < nup; ++i) copy_string(in, out);
}

std::string hex_key(std::uint64_t key) {
    char b[24];
    std::snprintf(b, sizeof b, "h_%016llX", static_cast<unsigned long long>(key));
    return b;
}

const char* kSelfIndexKey = "skate3.challenge.self";

ChallengeRuntime* runtime_of(lua_State* L) {
    return static_cast<ChallengeRuntime*>(lua_touserdata(L, lua_upvalueindex(1)));
}

// The global ChangeState (TU3 closure 0x82D05F10 over the graph).
int lua_change_state(lua_State* L) {
    auto* rt = runtime_of(L);
    const char* s = lua_tostring(L, 1);
    rt->change_state(s ? s : "");
    return 0;
}

// A native: upvalue 1 the runtime, upvalue 2 the ChallengeNative, upvalue 3 its "Module.Name".
int lua_native(lua_State* L) {
    auto* rt = runtime_of(L);
    auto* fn = static_cast<ChallengeNative*>(lua_touserdata(L, lua_upvalueindex(2)));
    const int n = lua_gettop(L);
    std::vector<ChallengeValue> args;
    args.reserve(static_cast<std::size_t>(n));
    for (int i = 1; i <= n; ++i) args.push_back(ChallengeRuntime::read(L, i, 3));
    std::vector<ChallengeValue> results;
    try {
        results = (*fn)(*rt, args);
    } catch (const std::exception& e) {
        return luaL_error(L, "%s: %s", lua_tostring(L, lua_upvalueindex(3)), e.what());
    }
    for (const auto& r : results) ChallengeRuntime::push(L, r);
    return static_cast<int>(results.size());
}

// print -> the runtime's log (TU3's print goes to the debug channel).
int lua_print(lua_State* L) {
    auto* rt = runtime_of(L);
    std::string line;
    const int n = lua_gettop(L);
    for (int i = 1; i <= n; ++i) {
        if (i > 1) line += '\t';
        lua_getglobal(L, "tostring");
        lua_pushvalue(L, i);
        lua_call(L, 1, 1);
        const char* s = lua_tostring(L, -1);
        line += s ? s : "?";
        lua_pop(L, 1);
    }
    rt->log("print: " + line);
    return 0;
}

// self.__index: the provider's field, cached in the table (rawset) so a table field keeps its identity.
int lua_self_index(lua_State* L) {
    auto* provider = static_cast<const ChallengeDataProvider*>(lua_touserdata(L, lua_upvalueindex(1)));
    if (lua_type(L, 2) != LUA_TSTRING) { lua_pushnil(L); return 1; }
    const char* name = lua_tostring(L, 2);
    const auto v = provider->field(name);
    if (!v) { lua_pushnil(L); return 1; }
    ChallengeRuntime::push(L, *v);
    lua_pushvalue(L, 2);
    lua_pushvalue(L, -2);
    lua_rawset(L, 1);
    return 1;
}

// A missing native: upvalue 1 the runtime, upvalue 2 "Module.Name".
int lua_missing(lua_State* L) {
    auto* rt = runtime_of(L);
    const std::string name = lua_tostring(L, lua_upvalueindex(2));
    const int n = lua_gettop(L);
    std::vector<ChallengeValue> args;
    for (int i = 1; i <= n; ++i) args.push_back(ChallengeRuntime::read(L, i, 2));
    const auto results = rt->missing_native(name, args);
    for (const auto& r : results) ChallengeRuntime::push(L, r);
    return static_cast<int>(results.size());
}

// module.__index (upvalue 1 runtime, upvalue 2 module name): a stub for an unknown native, cached in the module.
int lua_module_index(lua_State* L) {
    if (lua_type(L, 2) != LUA_TSTRING) { lua_pushnil(L); return 1; }
    std::string name = lua_tostring(L, lua_upvalueindex(2));
    name += ".";
    name += lua_tostring(L, 2);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_pushlstring(L, name.data(), name.size());
    lua_pushcclosure(L, lua_missing, 2);
    lua_pushvalue(L, 2);
    lua_pushvalue(L, -2);
    lua_rawset(L, 1);
    return 1;
}

void set_module_metatable(lua_State* L, int table, ChallengeRuntime* rt, const std::string& module) {
    if (table < 0) table = lua_gettop(L) + table + 1;
    lua_createtable(L, 0, 1);
    lua_pushlightuserdata(L, rt);
    lua_pushlstring(L, module.data(), module.size());
    lua_pushcclosure(L, lua_module_index, 2);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, table);
}

// _G.__index: an unknown global that looks like a module (capitalised) becomes an empty module table with stubs.
int lua_global_index(lua_State* L) {
    auto* rt = runtime_of(L);
    if (lua_type(L, 2) != LUA_TSTRING) { lua_pushnil(L); return 1; }
    const std::string name = lua_tostring(L, 2);
    if (name.empty() || !(name[0] >= 'A' && name[0] <= 'Z') || name.starts_with("h_")) { lua_pushnil(L); return 1; }
    lua_newtable(L);
    set_module_metatable(L, -1, rt, name);
    lua_pushvalue(L, 2);
    lua_pushvalue(L, -2);
    lua_rawset(L, 1);
    rt->log("MISSING module " + name);
    return 1;
}

} // namespace

std::vector<ChallengeValue> ChallengeRuntime::missing_native(const std::string& name, std::span<const ChallengeValue> args) {
    if (missing_) return missing_(*this, name, args);
    log_.push_back("MISSING " + name);
    return {};
}

void ChallengeRuntime::install_missing_metatables() {
    // every module table already registered
    lua_pushnil(L_);
    std::vector<std::string> modules;
    while (lua_next(L_, LUA_GLOBALSINDEX) != 0) {
        if (lua_type(L_, -2) == LUA_TSTRING && lua_istable(L_, -1)) {
            const std::string k = lua_tostring(L_, -2);
            if (!k.empty() && k[0] >= 'A' && k[0] <= 'Z' && !lua_getmetatable(L_, -1)) modules.push_back(k);
            else if (!k.empty() && k[0] >= 'A' && k[0] <= 'Z') lua_pop(L_, 1);
        }
        lua_pop(L_, 1);
    }
    for (const auto& m : modules) {
        lua_getglobal(L_, m.c_str());
        set_module_metatable(L_, -1, this, m);
        lua_pop(L_, 1);
    }
    lua_pushvalue(L_, LUA_GLOBALSINDEX);
    lua_createtable(L_, 0, 1);
    lua_pushlightuserdata(L_, this);
    lua_pushcclosure(L_, lua_global_index, 1);
    lua_setfield(L_, -2, "__index");
    lua_setmetatable(L_, -2);
    lua_pop(L_, 1);
}

std::vector<std::uint8_t> host_lua_chunk_from_tu3(std::span<const std::uint8_t> chunk) {
    ChunkReader in(chunk);
    in.header();
    ChunkWriter out;
    const std::uint8_t header[12] = {0x1b, 'L', 'u', 'a', 0x51, 0, 1, static_cast<std::uint8_t>(sizeof(int)),
                                     static_cast<std::uint8_t>(sizeof(std::size_t)), 4, static_cast<std::uint8_t>(sizeof(lua_Number)), 0};
    out.bytes(header);
    copy_function(in, out, 0);
    if (!in.done()) throw std::runtime_error("trailing bytes after Lua chunk");
    return out.out;
}

void ChallengeRuntime::push(lua_State* L, const ChallengeValue& v) {
    switch (v.kind) {
    case ChallengeValue::Kind::Nil: lua_pushnil(L); break;
    case ChallengeValue::Kind::Bool: lua_pushboolean(L, v.b); break;
    case ChallengeValue::Kind::Number: lua_pushnumber(L, static_cast<lua_Number>(v.n)); break; // TU3's float lua_Number
    case ChallengeValue::Kind::String: lua_pushlstring(L, v.s.data(), v.s.size()); break;
    case ChallengeValue::Kind::Handle: lua_pushlightuserdata(L, reinterpret_cast<void*>(static_cast<std::uintptr_t>(v.key))); break;
    case ChallengeValue::Kind::Table:
    case ChallengeValue::Kind::Opaque: {
        lua_createtable(L, static_cast<int>(v.items.size()), static_cast<int>(v.fields.size()) + 2);
        for (std::size_t i = 0; i < v.items.size(); ++i) {
            push(L, v.items[i]);
            lua_rawseti(L, -2, static_cast<int>(i + 1));
        }
        for (const auto& [k, f] : v.fields) {
            lua_pushlstring(L, k.data(), k.size());
            push(L, f);
            lua_rawset(L, -3);
        }
        if (v.kind == ChallengeValue::Kind::Opaque) { // the struct's identity rides along for natives
            lua_pushliteral(L, "__type");
            lua_pushlstring(L, v.s.data(), v.s.size());
            lua_rawset(L, -3);
            lua_pushliteral(L, "__raw");
            lua_pushlstring(L, reinterpret_cast<const char*>(v.raw.data()), v.raw.size());
            lua_rawset(L, -3);
            lua_pushliteral(L, "__key"); // exact: a float lua_Number holds 24 bits (the host reads it back, the scripts never do)
            lua_pushlightuserdata(L, reinterpret_cast<void*>(static_cast<std::uintptr_t>(v.key & 0xFFFFFFFFFFFFull)));
            lua_rawset(L, -3);
        }
        break;
    }
    }
}

ChallengeValue ChallengeRuntime::read(lua_State* L, int index, int depth) {
    if (index < 0 && index > LUA_REGISTRYINDEX) index = lua_gettop(L) + index + 1;
    switch (lua_type(L, index)) {
    case LUA_TBOOLEAN: return ChallengeValue::boolean(lua_toboolean(L, index) != 0);
    case LUA_TLIGHTUSERDATA: return ChallengeValue::handle(reinterpret_cast<std::uintptr_t>(lua_touserdata(L, index)));
    case LUA_TNUMBER: return ChallengeValue::number(lua_tonumber(L, index));
    case LUA_TSTRING: { std::size_t n = 0; const char* s = lua_tolstring(L, index, &n); return ChallengeValue::string(std::string(s, n)); }
    case LUA_TTABLE: {
        ChallengeValue t = ChallengeValue::table();
        if (lua_getmetatable(L, index)) { // `self`
            lua_pop(L, 1);
            t.kind = ChallengeValue::Kind::Opaque;
            t.s = "self";
            return t;
        }
        if (depth <= 0) return t;
        lua_pushliteral(L, "__type");
        lua_rawget(L, index);
        if (lua_isstring(L, -1)) {
            t.kind = ChallengeValue::Kind::Opaque;
            t.s = lua_tostring(L, -1);
            lua_pushliteral(L, "__raw");
            lua_rawget(L, index);
            std::size_t n = 0;
            if (const char* r = lua_tolstring(L, -1, &n)) t.raw.assign(r, r + n);
            lua_pop(L, 1);
            lua_pushliteral(L, "__key");
            lua_rawget(L, index);
            t.key = reinterpret_cast<std::uintptr_t>(lua_touserdata(L, -1));
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        const int n = static_cast<int>(lua_objlen(L, index));
        for (int i = 1; i <= n && i <= 256; ++i) {
            lua_rawgeti(L, index, i);
            t.items.push_back(read(L, -1, depth - 1));
            lua_pop(L, 1);
        }
        lua_pushnil(L);
        int count = 0;
        while (lua_next(L, index) != 0 && count < 256) {
            if (lua_type(L, -2) == LUA_TSTRING) {
                std::string k = lua_tostring(L, -2);
                if (k != "__type" && k != "__raw" && k != "__key") t.fields.emplace_back(std::move(k), read(L, -1, depth - 1));
                ++count;
            }
            lua_pop(L, 1);
        }
        return t;
    }
    default: return {};
    }
}

ChallengeRuntime::ChallengeRuntime(ChallengeGraphCode graph, std::shared_ptr<const ChallengeDataProvider> self, std::uint64_t activity_key)
    : graph_(std::move(graph)), self_(std::move(self)), activity_key_(activity_key) {
    L_ = luaL_newstate();
    if (!L_) throw std::runtime_error("Lua state");
    // TU3's challenge states have base, table, string and math (the handlers call print, table.getn / insert / remove / sort,
    // string.format, math.min).
    lua_pushcfunction(L_, luaopen_base); lua_call(L_, 0, 0);
    lua_pushcfunction(L_, luaopen_table); lua_call(L_, 0, 0);
    lua_pushcfunction(L_, luaopen_string); lua_call(L_, 0, 0);
    lua_pushcfunction(L_, luaopen_math); lua_call(L_, 0, 0);
    lua_pushlightuserdata(L_, this);
    lua_pushcclosure(L_, lua_print, 1);
    lua_setglobal(L_, "print");
    lua_pushlightuserdata(L_, this);
    lua_pushcclosure(L_, lua_change_state, 1);
    lua_setglobal(L_, "ChangeState");

    for (const auto& state : graph_.states) {
        auto& by_message = handlers_[state.name];
        for (const auto& h : state.handlers) {
            const auto name = hex_key(h.key);
            std::vector<std::uint8_t> host;
            try {
                host = host_lua_chunk_from_tu3(h.bytecode);
            } catch (const std::exception& e) {
                log_.push_back("LOAD " + state.name + "/" + h.message + ": " + e.what());
                continue;
            }
            const std::string chunk = graph_.name + "/" + state.name + "/" + h.message;
            if (luaL_loadbuffer(L_, reinterpret_cast<const char*>(host.data()), host.size(), chunk.c_str()) != 0 ||
                lua_pcall(L_, 0, 0, 0) != 0) {
                log_.push_back("LOAD " + chunk + ": " + (lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "?"));
                lua_pop(L_, 1);
                continue;
            }
            lua_getglobal(L_, name.c_str());
            const bool defined = lua_isfunction(L_, -1);
            lua_pop(L_, 1);
            if (!defined) { log_.push_back("LOAD " + chunk + ": defines no " + name); continue; }
            by_message[h.message].push_back(name);
        }
    }
    self_table();
    lua_createtable(L_, 0, 64); // vars (cStateGraph::PushActivityVars 0x82D057C0): kActivityID
    lua_pushliteral(L_, "kActivityID");
    lua_pushnumber(L_, static_cast<lua_Number>(activity_key_ & 0xFFFFFFFFull)); // a float as in TU3 (no native reads it back)
    lua_rawset(L_, -3);
    vars_ref_ = luaL_ref(L_, LUA_REGISTRYINDEX);
    lua_createtable(L_, 0, 16); // SharedVarsTable_0x<key> (0x82D04758)
    globals_ref_ = luaL_ref(L_, LUA_REGISTRYINDEX);
    lua_createtable(L_, 0, 4);
    extra_ref_ = luaL_ref(L_, LUA_REGISTRYINDEX);
}

ChallengeRuntime::~ChallengeRuntime() {
    if (L_) lua_close(L_);
}

void ChallengeRuntime::self_table() {
    lua_createtable(L_, 0, 32);
    lua_createtable(L_, 0, 1);
    lua_pushlightuserdata(L_, const_cast<ChallengeDataProvider*>(self_.get()));
    lua_pushcclosure(L_, lua_self_index, 1);
    lua_setfield(L_, -2, "__index");
    lua_setmetatable(L_, -2);
    self_ref_ = luaL_ref(L_, LUA_REGISTRYINDEX);
}

void ChallengeRuntime::add_native(const std::string& module, const std::string& name, ChallengeNative fn) {
    lua_getglobal(L_, module.c_str());
    if (!lua_istable(L_, -1)) {
        lua_pop(L_, 1);
        lua_newtable(L_);
        lua_pushvalue(L_, -1);
        lua_setglobal(L_, module.c_str());
    }
    natives_.push_back(std::make_unique<ChallengeNative>(std::move(fn)));
    lua_pushlightuserdata(L_, this);
    lua_pushlightuserdata(L_, natives_.back().get());
    const std::string label = module + "." + name;
    lua_pushlstring(L_, label.data(), label.size());
    lua_pushcclosure(L_, lua_native, 3);
    lua_setfield(L_, -2, name.c_str());
    lua_pop(L_, 1);
}

void ChallengeRuntime::add_enum(const std::string& module, const std::string& name, const std::vector<std::pair<std::string, double>>& values) {
    ChallengeValue t = ChallengeValue::table();
    for (const auto& [k, v] : values) t.set(k, ChallengeValue::number(v));
    add_value(module, name, t);
}

void ChallengeRuntime::add_value(const std::string& module, const std::string& name, const ChallengeValue& value) {
    lua_getglobal(L_, module.c_str());
    if (!lua_istable(L_, -1)) {
        lua_pop(L_, 1);
        lua_newtable(L_);
        lua_pushvalue(L_, -1);
        lua_setglobal(L_, module.c_str());
    }
    push(L_, value);
    lua_setfield(L_, -2, name.c_str());
    lua_pop(L_, 1);
}

void ChallengeRuntime::start(const std::string& initial_state) {
    install_missing_metatables();
    change_state(initial_state);
    pump();
}

void ChallengeRuntime::post(std::string message, ChallengeValue fields) {
    queue_.push_back(Item{false, std::move(message), std::move(fields)});
}

void ChallengeRuntime::change_state(const std::string& state) {
    queue_.push_back(Item{true, state, {}});
}

void ChallengeRuntime::tick() {
    std::vector<int> expired;
    for (auto it = timers_.begin(); it != timers_.end();) {
        if (it->second.removed) { it = timers_.erase(it); continue; }
        // cChallengeTimerManager::Update 0x82D57960: a countdown at <= 0 sends its expiry, else it counts down one frame.
        if (it->second.frames <= 0) { expired.push_back(it->first); it = timers_.erase(it); continue; }
        --it->second.frames;
        ++it;
    }
    for (const int id : expired) {
        ChallengeValue m = ChallengeValue::table();
        m.set("TimerID", ChallengeValue::number(id));
        post("timerexpired", std::move(m));
    }
    pump();
}

void ChallengeRuntime::pump() {
    if (delivering_) return; // a native posted mid-handler: the outer loop picks it up
    process_queue();
}

void ChallengeRuntime::process_queue() {
    delivering_ = true;
    int guard = 0;
    while (!queue_.empty()) {
        if (++guard > 20000) { error_ = "message loop does not settle"; log_.push_back("ERROR " + error_); queue_.clear(); break; }
        Item item = std::move(queue_.front());
        queue_.pop_front();
        if (item.change) execute_change(item.name);
        else deliver(item.name, item.fields);
    }
    delivering_ = false;
}

void ChallengeRuntime::execute_change(const std::string& state) {
    if (state == current_) return;
    if (!handlers_.contains(state) && !graph_.states.empty()) {
        bool known = false;
        for (const auto& s : graph_.states) known = known || s.name == state;
        if (!known) { log_.push_back("ChangeState to unknown state " + state); return; }
    }
    ChallengeValue none = ChallengeValue::table();
    if (!current_.empty()) {
        push(L_, none);
        const int ref = luaL_ref(L_, LUA_REGISTRYINDEX);
        run_handlers(current_, "stateexit", ref);
        luaL_unref(L_, LUA_REGISTRYINDEX, ref);
    }
    log_.push_back("STATE " + (current_.empty() ? std::string("-") : current_) + " -> " + state);
    current_ = state;
    ++state_entries_;
    push(L_, none);
    const int ref = luaL_ref(L_, LUA_REGISTRYINDEX);
    run_handlers(current_, "stateenter", ref);
    luaL_unref(L_, LUA_REGISTRYINDEX, ref);
}

void ChallengeRuntime::deliver(const std::string& message, const ChallengeValue& fields) {
    push(L_, fields);
    const int ref = luaL_ref(L_, LUA_REGISTRYINDEX);
    run_handlers("global", message, ref); // 0x82D05D38: the global state's handlers, then the current state's
    if (current_ != "global") run_handlers(current_, message, ref);
    luaL_unref(L_, LUA_REGISTRYINDEX, ref);
}

void ChallengeRuntime::run_handlers(const std::string& state, const std::string& message, int message_ref) {
    const auto s = handlers_.find(state);
    if (s == handlers_.end()) return;
    const auto m = s->second.find(message);
    if (m == s->second.end()) return;
    for (const auto& name : m->second) {
        lua_getglobal(L_, name.c_str());
        lua_rawgeti(L_, LUA_REGISTRYINDEX, self_ref_);
        lua_rawgeti(L_, LUA_REGISTRYINDEX, message_ref);
        lua_rawgeti(L_, LUA_REGISTRYINDEX, vars_ref_);
        lua_rawgeti(L_, LUA_REGISTRYINDEX, globals_ref_);
        lua_rawgeti(L_, LUA_REGISTRYINDEX, extra_ref_);
        if (lua_pcall(L_, 5, 0, 0) != 0) {
            const std::string e = lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "?";
            lua_pop(L_, 1);
            log_.push_back("ERROR " + state + "/" + message + ": " + e);
            if (error_.empty()) error_ = state + "/" + message + ": " + e;
        }
    }
}

int ChallengeRuntime::add_timer(double seconds, bool hud) {
    const int id = ++timer_counter_;
    timers_[id] = Timer{static_cast<int>(static_cast<float>(seconds) * 60.0f), false, hud};
    return id;
}

void ChallengeRuntime::remove_timer(int id) {
    if (auto it = timers_.find(id); it != timers_.end()) it->second.removed = true;
}

bool ChallengeRuntime::reset_timer(int id, double seconds) {
    const auto it = timers_.find(id);
    if (it == timers_.end() || it->second.removed) return false;
    it->second.frames = static_cast<int>(static_cast<float>(seconds) * 60.0f);
    return true;
}

std::optional<double> ChallengeRuntime::timer_seconds_left(int id) const {
    const auto it = timers_.find(id);
    if (it == timers_.end() || it->second.removed) return std::nullopt;
    return it->second.frames / 60.0;
}

std::vector<ChallengeRuntime::TimerView> ChallengeRuntime::timers() const {
    std::vector<TimerView> out;
    for (const auto& [id, t] : timers_) if (!t.removed) out.push_back({id, t.frames, t.hud});
    return out;
}

std::vector<std::string> ChallengeRuntime::take_log() {
    return std::exchange(log_, {});
}

ChallengeValue ChallengeRuntime::vars_snapshot(int depth) const {
    lua_rawgeti(L_, LUA_REGISTRYINDEX, vars_ref_);
    auto v = read(L_, -1, depth);
    lua_pop(L_, 1);
    return v;
}

std::optional<ChallengeValue> ChallengeRuntime::var(std::string_view name, int depth) const {
    lua_rawgeti(L_, LUA_REGISTRYINDEX, vars_ref_);
    lua_pushlstring(L_, name.data(), name.size());
    lua_rawget(L_, -2);
    std::optional<ChallengeValue> out;
    if (!lua_isnil(L_, -1)) out = read(L_, -1, depth);
    lua_pop(L_, 2);
    return out;
}

} // namespace skate3::missions
