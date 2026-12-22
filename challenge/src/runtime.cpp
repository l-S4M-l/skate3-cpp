// SPDX-License-Identifier: GPL-3.0-only
// TU3 addresses and the evidence behind each rule: research/CAREER_STORY.md section 3.
#include "skate3/challenge/runtime.hpp"
#include "lua_values.hpp"
extern "C" {
#include "lauxlib.h"
#include "lua.h"
}
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace skate3::challenge {
namespace {
struct Binding { const char* module; const char* member; int kind; std::uint32_t address; };
constexpr Binding kBindings[] = {
#include "tu3_bindings.inc"
};
struct EnumRow { const char* module; const char* table; const char* name; int number; const char* text; };
constexpr EnumRow kEnums[] = {
#include "tu3_enums.inc"
};

std::string hex_key(std::uint64_t id) {
    char text[32];
    std::snprintf(text, sizeof text, "0x%016llx", static_cast<unsigned long long>(id)); // "0x%016I64x" (cStateGraph ctor 0x82D06530)
    return text;
}
std::string handler_global(std::uint64_t key) {
    char text[32];
    std::snprintf(text, sizeof text, "h_%016llX", static_cast<unsigned long long>(key)); // "h_%016I64X" (0x82D06DF8)
    return text;
}
int traceback(lua_State* L) {
    // The message plus where it happened (debug.traceback is not loaded: build it from lua_getstack).
    std::string text = lua_tostring(L, 1) ? lua_tostring(L, 1) : "(error object is not a string)";
    lua_Debug frame;
    for (int level = 1; level < 6 && lua_getstack(L, level, &frame); ++level) {
        lua_getinfo(L, "Sl", &frame);
        if (frame.currentline > 0) text += std::string(" <- ") + frame.short_src + ":" + std::to_string(frame.currentline);
    }
    lua_pushlstring(L, text.data(), text.size());
    return 1;
}
} // namespace

std::uint64_t fnv1_64(std::string_view text) {
    std::uint64_t h = 0xCBF29CE484222325ull;
    for (const unsigned char c : text) h = (h * 0x100000001B3ull) ^ c;
    return h;
}

std::optional<int> enum_number(std::string_view table, std::string_view name) {
    for (const auto& row : kEnums)
        if (table == row.table && name == row.name) return row.number;
    return std::nullopt;
}

std::uint32_t hash32(std::string_view text) {
    const auto mix = [](std::uint32_t& a, std::uint32_t& b, std::uint32_t& c) {
        a -= b; a -= c; a ^= c >> 13;
        b -= c; b -= a; b ^= a << 8;
        c -= a; c -= b; c ^= b >> 13;
        a -= b; a -= c; a ^= c >> 12;
        b -= c; b -= a; b ^= a << 16;
        c -= a; c -= b; c ^= b >> 5;
        a -= b; a -= c; a ^= c >> 3;
        b -= c; b -= a; b ^= a << 10;
        c -= a; c -= b; c ^= b >> 15;
    };
    const auto word = [](const unsigned char* p) { return std::uint32_t(p[0]) | std::uint32_t(p[1]) << 8 | std::uint32_t(p[2]) << 16 | std::uint32_t(p[3]) << 24; };
    std::uint32_t a = 0x9E3779B9u, b = 0x9E3779B9u, c = 0xABCDEF00u;
    const auto* p = reinterpret_cast<const unsigned char*>(text.data());
    std::size_t left = text.size();
    while (left >= 12) {
        a += word(p); b += word(p + 4); c += word(p + 8);
        mix(a, b, c);
        p += 12; left -= 12;
    }
    c += static_cast<std::uint32_t>(text.size());
    unsigned char tail[12]{};
    std::memcpy(tail, p, left);
    a += word(tail); b += word(tail + 4);
    c += (std::uint32_t(tail[8]) | std::uint32_t(tail[9]) << 8 | std::uint32_t(tail[10]) << 16) << 8;
    mix(a, b, c);
    return c;
}

const missions::StateDef* Template::find(std::uint64_t key) const {
    const auto it = states.find(key);
    return it == states.end() ? nullptr : &def.states[it->second];
}

std::string Graph::state_name() const {
    const auto* state = tmpl ? tmpl->find(current) : nullptr;
    return state ? state->name : current ? "(unknown state)" : "(no state)";
}

// ---------------------------------------------------------------------------------------------------------- natives
struct NativeRecord {
    Runtime* runtime{};
    std::string module, name;
    Native native;
    bool reported{};
};

struct Runtime::Impl {
    missions::ChallengeLua lua;
    std::deque<NativeRecord> natives;
    std::map<std::string, NativeRecord*, std::less<>> by_name;
    std::set<std::string> called_missing;
    LuaValues values;
    explicit Impl(Runtime& runtime) : values(runtime) {}
};

namespace {
int native_trampoline(lua_State* L) {
    auto* record = static_cast<NativeRecord*>(lua_touserdata(L, lua_upvalueindex(1)));
    int result = -1;
    {
        Call call(L, *record->runtime);
        if (!record->native) {
            if (!record->reported) {
                record->reported = true;
                record->runtime->impl_missing(record->module + "." + record->name);
            }
            return 0;
        }
        try {
            result = record->native(call);
        } catch (const std::exception& error) {
            const std::string text = record->module + "." + record->name + ": " + error.what();
            lua_pushlstring(L, text.data(), text.size());
            result = -1;
        }
    }
    return result < 0 ? lua_error(L) : result;
}
int change_state(lua_State* L) { // sub_82D05F10: one argument, converted with tostring; queued
    auto* runtime = static_cast<Runtime*>(lua_touserdata(L, lua_upvalueindex(1)));
    auto* graph = static_cast<Graph*>(lua_touserdata(L, lua_upvalueindex(2)));
    std::size_t length = 0;
    const char* name = lua_tolstring(L, 1, &length);
    if (name && graph) runtime->impl_request_state(*graph, std::string_view(name, length));
    return 0;
}
// A table that is kept between deliveries under its registry name, made on first use.
void push_kept_table(lua_State* L, const char* name) {
    lua_getfield(L, LUA_REGISTRYINDEX, name);
    if (!lua_isnil(L, -1)) return;
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_setfield(L, LUA_REGISTRYINDEX, name);
}
// The progression Lua's one `globalvars` table for every graph (sub_82D04980).
void push_globalvars(lua_State* L) { push_kept_table(L, "SharedVarsTable_0xce5b5265bcf0388c"); }

int script_print(lua_State* L) { // TU3 replaces print with a no-op (sub_82D9E0A0); the port can show it while tracing
    auto* runtime = static_cast<Runtime*>(lua_touserdata(L, lua_upvalueindex(1)));
    if (!runtime->trace || !runtime->log) return 0;
    std::string text = "CHALLENGE_PRINT";
    for (int i = 1; i <= lua_gettop(L); ++i) {
        std::size_t length = 0;
        lua_getglobal(L, "tostring");
        lua_pushvalue(L, i);
        lua_call(L, 1, 1);
        const char* part = lua_tolstring(L, -1, &length);
        text += ' ';
        if (part) text.append(part, length);
        lua_pop(L, 1);
    }
    runtime->log(text);
    return 0;
}
} // namespace

void Runtime::impl_push_self(Activity& activity) { impl_->values.push_self(lua(), activity); }

void Runtime::impl_missing(const std::string& name) {
    impl_->called_missing.insert(name);
    std::string where;
    if (current_graph_) where = " (in " + current_graph_->name + "/" + current_graph_->state_name() + (current_ ? ", " + current_->id : std::string()) + ")";
    report("CHALLENGE_NATIVE missing " + name + where);
}
void Runtime::impl_request_state(Graph& graph, std::string_view name) { request_state(graph, name); }

Runtime::Runtime(const assets::ChallengeDb& db) : db_(db), impl_(std::make_unique<Impl>(*this)) {
    auto* L = impl_->lua.state();
    impl_->values.install(L);
    // print: a no-op in TU3; InitVars from TU3's own literal (objectives Lua 0x82C71A70, progression Lua 0x827CF370).
    lua_pushlightuserdata(L, this);
    lua_pushcclosure(L, script_print, 1);
    lua_setglobal(L, "print");
    if (luaL_dostring(L, "function _G.InitVars( table, name, value ) if( table[ name ] == nil ) then table[ name ] = value; end end") != 0)
        throw std::runtime_error("Lua: InitVars did not load");
    // Every member TU3 binds, as a reporting stub (functions) or an empty table (constant tables), then the constants.
    for (const auto& binding : kBindings) {
        lua_getglobal(L, binding.module);
        if (!lua_istable(L, -1)) {
            lua_pop(L, 1);
            lua_newtable(L);
            lua_pushvalue(L, -1);
            lua_setglobal(L, binding.module);
        }
        if (binding.kind == 3) {
            lua_newtable(L);
        } else {
            auto& record = impl_->natives.emplace_back();
            record.runtime = this;
            record.module = binding.module;
            record.name = binding.member;
            impl_->by_name[record.module + "." + record.name] = &record;
            lua_pushlightuserdata(L, &record);
            lua_pushcclosure(L, native_trampoline, 1);
        }
        lua_setfield(L, -2, binding.member);
        lua_pop(L, 1);
    }
    for (const auto& row : kEnums) {
        lua_getglobal(L, row.module);
        lua_getfield(L, -1, row.table);
        if (lua_istable(L, -1)) {
            if (row.text) lua_pushstring(L, row.text);
            else lua_pushnumber(L, static_cast<lua_Number>(row.number));
            lua_setfield(L, -2, row.name);
        }
        lua_pop(L, 2);
    }
    // cMsgEnterRealTime(port) 0x823B5268: queues message 0x7A98F6D1 for the presentation thread. Bound like a native so the
    // host can take it; unbound it reports itself once.
    {
        auto& record = impl_->natives.emplace_back();
        record.runtime = this;
        record.module = "_G";
        record.name = "cMsgEnterRealTime";
        impl_->by_name["_G.cMsgEnterRealTime"] = &record;
        lua_pushlightuserdata(L, &record);
        lua_pushcclosure(L, native_trampoline, 1);
        lua_setglobal(L, "cMsgEnterRealTime");
    }
    bind_core();
}

Runtime::~Runtime() = default;

lua_State* Runtime::lua() const { return impl_->lua.state(); }

std::map<std::string, bool> Runtime::global_flags() const {
    std::map<std::string, bool> out;
    auto* L = lua();
    push_globalvars(L);
    for (lua_pushnil(L); lua_next(L, -2) != 0; lua_pop(L, 1))
        if (lua_type(L, -2) == LUA_TSTRING && lua_isboolean(L, -1)) out[lua_tostring(L, -2)] = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    return out;
}

void Runtime::set_global_flag(const std::string& name, bool value) {
    auto* L = lua();
    push_globalvars(L);
    lua_pushboolean(L, value);
    lua_setfield(L, -2, name.c_str());
    lua_pop(L, 1);
}

void Runtime::report(std::string_view text) const {
    if (log) log(text);
}

void Runtime::bind(std::string_view module, std::string_view name, Native native) {
    const auto key = std::string(module) + "." + std::string(name);
    if (const auto it = impl_->by_name.find(key); it != impl_->by_name.end()) {
        it->second->native = std::move(native);
        return;
    }
    // A member TU3's tables do not list (a host extension): create it.
    auto* L = lua();
    auto& record = impl_->natives.emplace_back();
    record.runtime = this;
    record.module = module;
    record.name = name;
    record.native = std::move(native);
    impl_->by_name[key] = &record;
    lua_getglobal(L, record.module.c_str());
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setglobal(L, record.module.c_str());
    }
    lua_pushlightuserdata(L, &record);
    lua_pushcclosure(L, native_trampoline, 1);
    lua_setfield(L, -2, record.name.c_str());
    lua_pop(L, 1);
}

void Runtime::bind_enum(std::string_view module, std::string_view table, const std::vector<std::pair<std::string, Value>>& values) {
    auto* L = lua();
    const std::string module_name(module), table_name(table);
    lua_getglobal(L, module_name.c_str());
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setglobal(L, module_name.c_str());
    }
    lua_newtable(L);
    Call call(L, *this);
    for (const auto& [name, value] : values) {
        call.push(value);
        lua_setfield(L, -2, name.c_str());
    }
    lua_setfield(L, -2, table_name.c_str());
    lua_pop(L, 1);
}

std::vector<std::string> Runtime::missing_natives() const { return {impl_->called_missing.begin(), impl_->called_missing.end()}; }

std::vector<std::string> Runtime::unbound(std::string_view module) const {
    std::vector<std::string> out;
    for (const auto& record : impl_->natives)
        if (record.module == module && !record.native) out.push_back(record.name);
    return out;
}

void Runtime::push_attribute(const assets::ChallengeDb::Ref& owner, const assets::AttribValue& value, int element) {
    impl_->values.push_attribute(lua(), owner, value, element);
}

Runtime::Element Runtime::element(const void* pointer) const { return impl_->values.element(pointer); }

std::string Runtime::location_name(const void* pointer) const { // its first word is the name's offset
    const auto found = element(pointer);
    if (found.bytes.size() < 4) return {};
    const std::size_t at = std::size_t{found.bytes[0]} << 24 | std::size_t{found.bytes[1]} << 16 | std::size_t{found.bytes[2]} << 8 | found.bytes[3];
    if (!at || at >= found.heap.size()) return {};
    const auto from = found.heap.begin() + static_cast<std::ptrdiff_t>(at);
    return {from, std::find(from, found.heap.end(), std::uint8_t{0})};
}

// ------------------------------------------------------------------------------------------------------------ graphs
Template* Runtime::get_template(const assets::ChallengeDb::Ref& graph) {
    if (!graph) return nullptr;
    const auto key = graph.vault + "#" + hex_key(graph.collection->key);
    if (const auto it = templates_.find(key); it != templates_.end()) return it->second.get();
    auto tmpl = std::make_unique<Template>();
    std::vector<std::string> problems;
    tmpl->def = load_graph(db_, graph, &problems);
    for (const auto& problem : problems) report("CHALLENGE_GRAPH " + problem);
    // sub_82D066E0: states by FNV(Name); the three special states by name (the last of a duplicate name wins).
    for (std::size_t i = 0; i < tmpl->def.states.size(); ++i) {
        const auto& state = tmpl->def.states[i];
        tmpl->states[fnv1_64(state.name)] = i;
    }
    tmpl->global = tmpl->find(fnv1_64("global"));
    tmpl->initial = tmpl->find(fnv1_64("initial"));
    tmpl->complete = tmpl->find(fnv1_64("complete"));
    return templates_.emplace(key, std::move(tmpl)).first->second.get();
}

void Runtime::subscribe(Graph& graph, std::uint64_t key) { // sub_82D05328
    if (graph.subscribed == key) return;
    if (graph.subscribed) unsubscribe(graph);
    const auto* state = graph.tmpl->find(key);
    if (!state) return;
    const auto add = [&](const missions::StateDef& s) {
        for (const auto& handler : s.handlers) {
            bool present = false;
            const auto range = subscribers_.equal_range(handler.message_id);
            for (auto it = range.first; it != range.second; ++it) present |= it->second == &graph;
            if (!present) subscribers_.emplace(handler.message_id, &graph); // the post office never adds a pair twice
        }
    };
    add(*state);
    if (graph.tmpl->global) add(*graph.tmpl->global);
    graph.subscribed = key;
}

void Runtime::unsubscribe(Graph& graph) { // cStateGraph::Suspend 0x82D053B0
    for (auto it = subscribers_.begin(); it != subscribers_.end();) it = it->second == &graph ? subscribers_.erase(it) : std::next(it);
    graph.subscribed = 0;
}

void Runtime::start_graph(Graph& graph) { // sub_82D051A8
    if (!graph.tmpl) return;
    graph.active = true;
    if (graph.current == 0) {
        if (graph.tmpl->initial) queue_.push_back(ChangeState{&graph, fnv1_64("initial"), "initial"});
    } else {
        subscribe(graph, graph.current); // resume: re-subscribe only, no stateenter
    }
}

void Runtime::reset_graph(Graph& graph) { // sub_82D05250
    graph.active = false;
    unsubscribe(graph);
    auto* L = lua();
    lua_pushnil(L);
    lua_setfield(L, LUA_REGISTRYINDEX, hex_key(graph.id).c_str());
    graph.current = 0;
    // queued transitions of a reset graph are dropped by the `active` test when they run
}

void Runtime::request_state(Graph& graph, std::string_view name) { // EventSysStateChanger 0x8254E868: queued
    queue_.push_back(ChangeState{&graph, fnv1_64(name), std::string(name)});
}

void Runtime::transition(Graph& graph, std::uint64_t key, const std::string& name) { // sub_82D05980
    if (!graph.active) return;
    if (key == graph.current) return;
    const auto* old_state = graph.tmpl->find(graph.current);
    const auto* new_state = graph.tmpl->find(key);
    if (trace) report("CHALLENGE_STATE " + graph.name + (graph.owner ? " [" + graph.owner->id + "]" : std::string()) + ": " + graph.state_name() + " -> " + name + (new_state ? "" : " (NO SUCH STATE: the graph is dead until reset)"));
    if (old_state) deliver(graph, Message{kMsgStateExit, {}});
    unsubscribe(graph);
    graph.current = key; // stored even when the state does not exist
    if (new_state) {
        subscribe(graph, key);
        deliver(graph, Message{kMsgStateEnter, {}});
    }
    if (graph.on_complete && key == fnv1_64("complete")) graph.on_complete(graph);
}

void Runtime::deliver(Graph& graph, const Message& message) { // sub_82D05D38
    if (!graph.tmpl) return;
    std::vector<std::pair<const missions::StateDef*, const missions::HandlerDef*>> handlers;
    const auto collect = [&](const missions::StateDef* state) { // sub_82D06CF8: every handler with that id, array order
        if (!state) return;
        for (const auto& handler : state->handlers)
            if (handler.message_id == message.id) handlers.emplace_back(state, &handler);
    };
    collect(graph.tmpl->find(graph.current));
    collect(graph.tmpl->global);
    if (handlers.empty()) return;

    auto* L = lua();
    const int base = lua_gettop(L);
    auto* previous_graph = current_graph_;
    auto* previous_activity = current_;
    current_graph_ = &graph;
    current_ = graph.owner;

    // The five arguments, built once per graph per message: message, self, vars, sharedvars, globalvars.
    lua_pushcfunction(L, traceback);
    const int handler_index = lua_gettop(L);
    lua_newtable(L);
    {
        Call call(L, *this);
        for (const auto& [name, value] : message.fields) {
            call.push(value);
            lua_setfield(L, -2, name.c_str());
        }
    }
    const int message_index = lua_gettop(L);
    if (graph.owner) impl_->values.push_self(L, *graph.owner);
    else if (Call call(L, *this); graph.push_self) graph.push_self(call);
    else lua_newtable(L); // a progression graph's self is an empty table (sub_82C1B2B8)
    const int self_index = lua_gettop(L);
    const auto vars_key = hex_key(graph.id); // cStateGraph::PushActivityVars 0x82D057C0
    lua_getfield(L, LUA_REGISTRYINDEX, vars_key.c_str());
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushnumber(L, static_cast<lua_Number>(graph.id)); // kActivityID: the u64 as a float (__u64tod + frsp)
        lua_setfield(L, -2, "kActivityID");
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, vars_key.c_str());
    }
    const int vars_index = lua_gettop(L);
    if (graph.shared.empty()) lua_newtable(L); // sharedvars: a fresh empty table on every delivery (off_82326110 slot 1)
    else push_kept_table(L, graph.shared.c_str());
    const int shared_index = lua_gettop(L);
    if (persistent_globalvars) push_globalvars(L);
    else lua_newtable(L); // globalvars: a fresh empty table too for challenge graphs
    const int global_index = lua_gettop(L);

    // ChangeState is re-bound before every delivery with the graph as its upvalue.
    lua_pushlightuserdata(L, this);
    lua_pushlightuserdata(L, &graph);
    lua_pushcclosure(L, change_state, 2);
    lua_setglobal(L, "ChangeState");

    for (const auto& [state, handler] : handlers) {
        if (handler->chunk.empty()) continue;
        const auto label = graph.name + "/" + state->name + "/" + handler->message;
        if (!graph.tmpl->loaded.contains(handler->key)) { // sub_82D06F48: the chunk runs once, defining h_<key>
            try {
                impl_->lua.run_retail_chunk(handler->chunk, label);
                graph.tmpl->loaded.insert(handler->key);
            } catch (const std::exception& error) {
                report(std::string("CHALLENGE_LUA load error: ") + error.what());
                continue;
            }
        }
        if (trace) report("CHALLENGE_HANDLER " + label + (graph.owner ? " [" + graph.owner->id + "]" : std::string()));
        lua_getglobal(L, handler_global(handler->key).c_str());
        if (!lua_isfunction(L, -1)) {
            lua_pop(L, 1);
            report("CHALLENGE_LUA " + label + ": the chunk did not define " + handler_global(handler->key));
            continue;
        }
        lua_pushvalue(L, self_index);
        lua_pushvalue(L, message_index);
        lua_pushvalue(L, vars_index);
        lua_pushvalue(L, shared_index);
        lua_pushvalue(L, global_index);
        // TU3 calls unprotected (luaD_call): an error there is fatal. The port reports it and goes on with the next handler.
        if (lua_pcall(L, 5, 0, handler_index) != 0) {
            report("CHALLENGE_LUA error in " + label + (graph.owner ? " [" + graph.owner->id + "]" : std::string()) + ": " + (lua_tostring(L, -1) ? lua_tostring(L, -1) : "?"));
            lua_pop(L, 1);
        }
    }
    lua_settop(L, base);
    current_graph_ = previous_graph;
    current_ = previous_activity;
}

void Runtime::route(const Message& message) { // cLuaPostOffice::RouteMessage 0x82D04D48
    std::vector<Graph*> recipients; // fixed when routing starts
    const auto range = subscribers_.equal_range(message.id);
    for (auto it = range.first; it != range.second; ++it) recipients.push_back(it->second);
    for (auto* graph : recipients) deliver(*graph, message);
}

void Runtime::post(Message message) { queue_.push_back(std::move(message)); }

void Runtime::send(const Message& message) { route(message); }

void Runtime::dispatch() { // Events::Queues::cSinglePortBroadcaster::Dispatch 0x82B92890: until the queue is empty
    if (dispatching_) return;
    dispatching_ = true;
    std::size_t guard = 0;
    while (!queue_.empty()) {
        auto event = std::move(queue_.front());
        queue_.pop_front();
        if (auto* change = std::get_if<ChangeState>(&event)) transition(*change->graph, change->key, change->name);
        else route(std::get<Message>(event));
        if (++guard > 100000) { // HOST guard: a script that queues a state change from every stateenter would never drain
            report("CHALLENGE_QUEUE more than 100000 events in one dispatch: the rest is dropped");
            queue_.clear();
        }
    }
    dispatching_ = false;
}

Graph* Runtime::add_graph(const assets::ChallengeDb::Ref& record, std::uint64_t id) {
    auto* tmpl = get_template(record);
    if (!tmpl) return nullptr;
    auto& graph = free_graphs_.emplace_back(std::make_unique<Graph>());
    graph->name = tmpl->def.name;
    graph->id = id;
    graph->tmpl = tmpl;
    return graph.get();
}

void Runtime::remove_graph(Graph* graph) {
    if (!graph) return;
    reset_graph(*graph);
    // queued transitions of this graph must not run on a dead pointer
    std::erase_if(queue_, [&](const auto& event) {
        const auto* change = std::get_if<ChangeState>(&event);
        return change && change->graph == graph;
    });
    std::erase_if(free_graphs_, [&](const auto& g) { return g.get() == graph; });
}

// -------------------------------------------------------------------------------------------------------- activities
Activity* Runtime::activity(std::string_view challenge) {
    if (const auto it = activities_.find(challenge); it != activities_.end()) return it->second.get();
    auto records = find_challenge(db_, challenge);
    // An activity exists only when the StateGraph reference points at a challenge_stategraph record (sub_82BD28E0).
    if (!records || !records->graph) return nullptr;
    auto* tmpl = get_template(records->graph);
    if (!tmpl) return nullptr;
    auto activity = std::make_unique<Activity>();
    activity->id = std::string(challenge);
    activity->graph.name = tmpl->def.name;
    activity->graph.id = records->definition.collection->key; // the challenge record's key (not the graph's)
    activity->graph.tmpl = tmpl;
    activity->graph.owner = activity.get();
    activity->records = std::move(*records);
    return activities_.emplace(activity->id, std::move(activity)).first->second.get();
}

bool Runtime::start_main(std::string_view challenge) { // StartMainChallenge 0x82BD0490
    auto* next = activity(challenge);
    if (!next) return false;
    if (main_ && !main_->pending_reset) {
        main_->pending_reset = true;
        pending_reset_.push_back(main_);
    }
    main_ = next;
    pending_start_ = next;
    return true;
}

void Runtime::restart_main(bool no_message) { // RestartMainChallenge 0x82BD2008
    if (!main_) return;
    pending_restart_ = true;
    restart_no_message_ = no_message;
}

void Runtime::complete(Activity& activity, int type) { // cActivityManager::CompleteChallenge 0x82BD2090
    // Global-data field 0x122DB7B0F026DBEC: 0 or 3 = the activity is reset after it completes.
    int reset_mode = 0;
    if (activity.records.global_data)
        if (const auto* value = db_.field(activity.records.global_data, 0x122DB7B0F026DBECull); value && !value->array && value->raw.size() >= 4) reset_mode = value->as_int32();
    if ((reset_mode == 0 || reset_mode == 3) && !activity.pending_reset) {
        activity.pending_reset = true;
        pending_reset_.push_back(&activity);
    }
    if (on_complete) on_complete(activity, type, &activity == main_);
    if (&activity == main_) main_ = nullptr; // (suspended global activities resume here: not ported yet)
}

void Runtime::terminate(Activity& activity) { // sub_82D052D0 + pending reset
    if (activity.graph.active) deliver(activity.graph, Message{kMsgTerminateChallenge, {}});
    if (!activity.pending_reset) {
        activity.pending_reset = true;
        pending_reset_.push_back(&activity);
    }
    if (&activity == main_) main_ = nullptr;
}

void Runtime::update() { // sub_82BD0E98 (manager update) then the queue-6 dispatch (sub_8254ECB8), once per sim frame
    ++frame_;
    // pending resets first (sub_82BD10D0 / sub_82BD1138)
    const auto resets = std::exchange(pending_reset_, {});
    for (auto* activity : resets) {
        if (on_shutdown) on_shutdown(*activity);
        for (auto it = timers_.begin(); it != timers_.end();) it = it->second.owner == activity ? timers_.erase(it) : std::next(it);
        reset_graph(activity->graph);
        activity->pending_reset = false;
        if (pending_start_ == activity || main_ == activity) continue;
    }
    if (pending_start_ && (!ready_to_start || ready_to_start(*pending_start_))) {
        auto* starting = std::exchange(pending_start_, nullptr);
        start_graph(starting->graph); // queued ChangeState("initial")
        if (on_run_main) on_run_main(*starting);
    }
    if (pending_restart_ && main_) {
        pending_restart_ = false;
        if (!restart_no_message_) deliver(main_->graph, Message{kMsgRestartChallenge, {}}); // synchronous, current state + global
    }
    update_timers();
    dispatch();
}

void Runtime::update_timers() { // cChallengeTimerManager::Update 0x82D57960
    for (auto it = timers_.begin(); it != timers_.end();) {
        auto& [id, timer] = *it;
        if (timer.remove) {
            it = timers_.erase(it);
            continue;
        }
        if (!timer.countdown) {
            if (timer.frames == 0x7FFFFFFF) timer.remove = true;
            else if (!timer.paused) ++timer.frames;
        } else if (timer.frames <= 0) {
            post(Message{kMsgTimerExpired, {{"TimerID", static_cast<float>(id)}}});
            timer.remove = true; // erased at the next update unless ResetCountdownTimer clears the flag in the handler
        } else if (!timer.paused) {
            --timer.frames;
        }
        ++it;
    }
}

// ---------------------------------------------------------------------------------------------------- core natives
void Runtime::bind_core() {
    // ChallengeTimer (table 0x82327808). Seconds become frames with (int)((float)n * 60.0f); times come back as
    // frames * 0.016666668f; -1 when the id does not exist.
    const auto add_timer = [this](bool countdown, float seconds, Activity* owner) {
        const int id = ++next_timer_;
        Timer timer;
        timer.countdown = countdown;
        timer.frames = countdown ? static_cast<int>(seconds * 60.0f) : 0;
        timer.owner = owner;
        timers_[id] = timer;
        return id;
    };
    // Attrib.RefSpec(Attrib.ClassName.challenges, name): a challenge's record by its name ("Yes" to leaving Skate School; the only
    // class a retail script names).
    const auto challenges = assets::attrib_hash64("challenges");
    bind_enum("Attrib", "ClassName", {{"challenges", U64{challenges}}});
    bind("Attrib", "RefSpec", [this, challenges](Call& call) {
        const auto key = assets::attrib_hash64(call.string(2));
        assets::ChallengeDb::Ref found;
        for (const auto& bank : challenge_banks(db_))
            if ((found = db_.find(bank, challenges, key))) break;
        impl_->values.push_ref(call.lua(), challenges, key, found);
        return 1;
    });
    bind("ChallengeTimer", "AddCountdownTimer", [add_timer](Call& call) { return call.push(add_timer(true, call.number(1), nullptr)); });
    bind("ChallengeTimer", "AddHUDCountdownTimer", [add_timer](Call& call) { return call.push(add_timer(true, call.number(1), call.activity())); });
    bind("ChallengeTimer", "AddCountupTimer", [add_timer](Call& call) { return call.push(add_timer(false, 0.f, call.activity())); });
    const auto remove_timer = [this](Call& call) {
        if (const auto it = timers_.find(call.integer(1)); it != timers_.end()) it->second.remove = true;
        return 0;
    };
    bind("ChallengeTimer", "RemoveCountdownTimer", remove_timer);
    bind("ChallengeTimer", "RemoveHUDCountdownTimer", remove_timer);
    bind("ChallengeTimer", "RemoveCountupTimer", remove_timer);
    bind("ChallengeTimer", "ResetCountdownTimer", [this](Call& call) {
        if (const auto it = timers_.find(call.integer(1)); it != timers_.end()) {
            it->second.remove = false;
            it->second.frames = static_cast<int>(call.number(2) * 60.0f);
        }
        return 0;
    });
    const auto timer_time = [this](Call& call) {
        const auto it = timers_.find(call.integer(1));
        return call.push(it == timers_.end() ? -1.0f : static_cast<float>(it->second.frames) * 0.016666668f);
    };
    bind("ChallengeTimer", "GetCountupTime", timer_time);
    bind("ChallengeTimer", "GetCountdownTime", timer_time);
    bind("ChallengeTimer", "PauseTimer", [this](Call& call) {
        if (const auto it = timers_.find(call.integer(1)); it != timers_.end()) it->second.paused = true;
        return 0;
    });
    bind("ChallengeTimer", "UnpauseTimer", [this](Call& call) {
        if (const auto it = timers_.find(call.integer(1)); it != timers_.end()) it->second.paused = false;
        return 0;
    });
    // Challenge.CompleteChallenge(self, type = 0, flag = false) 0x8283FD00 (the win speech and the LivingMan call are the
    // host's: on_complete).
    bind("Challenge", "CompleteChallenge", [this](Call& call) {
        if (auto* activity = call.activity(1)) complete(*activity, call.integer(2, 0));
        return 0;
    });
}

// --------------------------------------------------------------------------------------------------------------- Call
int Call::count() const { return lua_gettop(state_); }
bool Call::is_nil(int index) const { return lua_isnoneornil(state_, index); }
float Call::number(int index, float fallback) const { return lua_isnumber(state_, index) ? static_cast<float>(lua_tonumber(state_, index)) : fallback; }
int Call::integer(int index, int fallback) const { return lua_isnumber(state_, index) ? static_cast<int>(lua_tonumber(state_, index)) : fallback; }
bool Call::boolean(int index, bool fallback) const { return lua_isnoneornil(state_, index) ? fallback : lua_toboolean(state_, index) != 0; }
std::string Call::string(int index, std::string_view fallback) const {
    if (lua_type(state_, index) == LUA_TSTRING || lua_type(state_, index) == LUA_TNUMBER) {
        lua_pushvalue(state_, index); // do not convert the argument itself
        std::size_t length = 0;
        const char* text = lua_tolstring(state_, -1, &length);
        std::string out(text ? text : "", text ? length : 0);
        lua_pop(state_, 1);
        return out;
    }
    return std::string(fallback);
}
std::optional<std::uint64_t> Call::u64(int index) const { return LuaValues::to_u64(state_, index); }
const void* Call::pointer(int index) const { return lua_islightuserdata(state_, index) ? lua_touserdata(state_, index) : nullptr; }
Activity* Call::activity(int index) const {
    if (index > 0)
        if (auto* activity = LuaValues::to_activity(state_, index)) return activity;
    return runtime_.current();
}
assets::ChallengeDb::Ref Call::refspec(int index) const { return LuaValues::to_ref(state_, index); }
int Call::push(std::monostate) { lua_pushnil(state_); return 1; }
int Call::push(bool value) { lua_pushboolean(state_, value); return 1; }
int Call::push(float value) { lua_pushnumber(state_, static_cast<lua_Number>(value)); return 1; }
int Call::push(std::string_view value) { lua_pushlstring(state_, value.data(), value.size()); return 1; }
int Call::push(U64 value) { LuaValues::push_u64(state_, value.value); return 1; }
int Call::push(LightPointer value) { lua_pushlightuserdata(state_, const_cast<void*>(value.pointer)); return 1; }
int Call::push_self(Activity& activity) { runtime_.impl_push_self(activity); return 1; }
int Call::push(const Value& value) {
    return std::visit([this](const auto& v) { return push(v); }, value);
}

} // namespace skate3::challenge
