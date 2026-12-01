// SPDX-License-Identifier: GPL-3.0-only
// TU3's challenge stategraph runtime (ChallengeRuntime::cStateGraph / cMessageHandler), running the game's own Lua handlers.
//
// RECOVERED (research/PARTY_PLAY.md "Runtime"):
//  - A challenge's StateGraph (db.big challenge_stategraph/<name>.vlt) lists challenge_states; each state lists
//    challenge_messagehandlers, one per message, whose Attrib::Blob is a Lua 5.1 chunk defining the global h_<KEY16HEX>.
//  - cMessageHandler::ExecuteScriptedHandler 0x82D06DF8 calls h_<KEY>(self, message, vars, globalvars, extra): `self` is the
//    challenge's data provider (its local / global data by field name), `vars` the activity's persistent table (kActivityID),
//    `globalvars` the shared table. 0x82D05D38 delivers a message to the "global" state's handlers, then the current state's.
//  - ChangeState (closure 0x82D05F10) queues cEventChangeState; 0x82D05980 then runs the old state's stateexit and the new
//    state's stateenter, and does nothing when the state is already current.
//  - ChallengeTimer.AddCountdownTimer 0x82D5C230: id = ++counter, frames = (int)(seconds * 60); RemoveCountdownTimer 0x82D5C4E0
//    marks it removed. An expired timer sends timerexpired { TimerID }.
// HOST: the chunks are TU3's little-endian 4-byte-size_t / float Lua bytecode, rewritten at load time for the host's size_t
// (host_lua_chunk_from_tu3). Since the career-story merge the shared Lua is built with TU3's float lua_Number (missions/
// CMakeLists.txt), so numbers compute in float as in TU3 (before: widened to double).
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

struct lua_State;

namespace skate3::missions {

// TU3 handler chunk -> a chunk the host Lua 5.1 loads (same instructions, constants and debug info). Throws on bad input.
std::vector<std::uint8_t> host_lua_chunk_from_tu3(std::span<const std::uint8_t> chunk);

struct ChallengeHandlerCode {
    std::string message;                 // lower case, as the record's Name (stateenter, timerexpired, wipeout ...)
    std::uint64_t key{};                 // the record key: the handler is the Lua global h_<KEY16HEX>
    std::vector<std::uint8_t> bytecode;  // the TU3 chunk as stored
};
struct ChallengeStateCode {
    std::string name;
    std::vector<ChallengeHandlerCode> handlers;
};
struct ChallengeGraphCode {
    std::string name;
    std::vector<ChallengeStateCode> states;
};

// A Lua value tree for message fields, native arguments / results and the challenge's data.
struct ChallengeValue {
    enum class Kind : std::uint8_t { Nil, Bool, Number, String, Table, Opaque, Handle };
    Kind kind = Kind::Nil;
    bool b = false;
    double n = 0;
    std::string s;                                            // String; Opaque: a type tag
    std::vector<std::pair<std::string, ChallengeValue>> fields; // Table string keys (and Opaque members)
    std::vector<ChallengeValue> items;                         // Table 1-based array part
    std::vector<std::uint8_t> raw;                             // Opaque: the struct's bytes as stored (big-endian)
    std::uint64_t key = 0;                                     // Opaque: a reference's key / locator hash

    static ChallengeValue nil() { return {}; }
    static ChallengeValue boolean(bool v) { ChallengeValue x; x.kind = Kind::Bool; x.b = v; return x; }
    static ChallengeValue number(double v) { ChallengeValue x; x.kind = Kind::Number; x.n = v; return x; }
    static ChallengeValue string(std::string v) { ChallengeValue x; x.kind = Kind::String; x.s = std::move(v); return x; }
    static ChallengeValue table() { ChallengeValue x; x.kind = Kind::Table; return x; }
    // A light userdata (TU3 pushes manager objects so: highlight / presentation / HUD groups); equal when the keys are.
    static ChallengeValue handle(std::uint64_t key) { ChallengeValue x; x.kind = Kind::Handle; x.key = key; return x; }
    ChallengeValue& set(std::string name, ChallengeValue v) { fields.emplace_back(std::move(name), std::move(v)); return *this; }
    const ChallengeValue* get(std::string_view name) const {
        for (const auto& [k, v] : fields) if (k == name) return &v;
        return nullptr;
    }
    bool truthy() const { return !(kind == Kind::Nil || (kind == Kind::Bool && !b)); }
};

// `self`: the challenge's fields by name (TU3 cLuaStateManager::MultiDataProviderMetaTable__index 0x82D9ED98). nullopt = nil.
class ChallengeDataProvider {
public:
    virtual ~ChallengeDataProvider() = default;
    virtual std::optional<ChallengeValue> field(std::string_view name) const = 0;
};

class ChallengeRuntime;
// The natives of one Lua module table ("HUD2", "Online" ...): fn(runtime, args) -> results.
using ChallengeNative = std::function<std::vector<ChallengeValue>(ChallengeRuntime&, std::span<const ChallengeValue>)>;

class ChallengeRuntime {
public:
    ChallengeRuntime(ChallengeGraphCode graph, std::shared_ptr<const ChallengeDataProvider> self, std::uint64_t activity_key);
    ~ChallengeRuntime();
    ChallengeRuntime(const ChallengeRuntime&) = delete;
    ChallengeRuntime& operator=(const ChallengeRuntime&) = delete;

    // Natives: a module table of functions, or of enum values (TU3 Lua::Binding::BindEnum tables).
    void add_native(const std::string& module, const std::string& name, ChallengeNative fn);
    void add_enum(const std::string& module, const std::string& name, const std::vector<std::pair<std::string, double>>& values);
    void add_value(const std::string& module, const std::string& name, const ChallengeValue& value);
    // A native the runtime has no entry for: `fallback(runtime, "Module.Name", args)`; without one it logs MISSING and returns
    // nothing. Installed on _G and every module table (so unknown modules resolve too).
    using MissingNative = std::function<std::vector<ChallengeValue>(ChallengeRuntime&, const std::string&, std::span<const ChallengeValue>)>;
    void set_missing_native(MissingNative fallback) { missing_ = std::move(fallback); }
    std::vector<ChallengeValue> missing_native(const std::string& name, std::span<const ChallengeValue> args);

    void start(const std::string& initial_state = "initial"); // queues the change into the initial state
    void post(std::string message, ChallengeValue fields = ChallengeValue::table());
    void change_state(const std::string& state);               // ChangeState, from a native or the host
    // One 60 Hz frame: timers count down (expiries post timerexpired), then queued messages and state changes are delivered.
    void tick();
    // Deliver what is queued without advancing timers (after the host posts events mid-frame).
    void pump();

    // ChallengeTimer (0x82D5C230 ...): ids from 1, frames = (int)(seconds * 60).
    int add_timer(double seconds, bool hud = false);
    void remove_timer(int id);
    bool reset_timer(int id, double seconds);
    std::optional<double> timer_seconds_left(int id) const;
    struct TimerView { int id; int frames_left; bool hud; };
    std::vector<TimerView> timers() const;

    const std::string& state() const { return current_; }
    std::uint64_t state_entries() const { return state_entries_; } // counts every state change (a re-entered state is a new entry)
    std::uint64_t activity_key() const { return activity_key_; }
    bool failed() const { return !error_.empty(); }
    const std::string& error() const { return error_; }
    std::vector<std::string> take_log();
    void log(std::string line) { log_.push_back(std::move(line)); }

    // The activity's persistent table, read back by the host (scores, letters, turn order ...).
    ChallengeValue vars_snapshot(int depth = 3) const;
    std::optional<ChallengeValue> var(std::string_view name, int depth = 3) const;
    lua_State* lua() const { return L_; }

    // Conversions used by natives.
    static void push(lua_State*, const ChallengeValue&);
    static ChallengeValue read(lua_State*, int index, int depth = 4);

private:
    struct Timer { int frames = 0; bool removed = false; bool hud = false; };
    struct Item { bool change = false; std::string name; ChallengeValue fields; };
    void deliver(const std::string& message, const ChallengeValue& fields);
    void run_handlers(const std::string& state, const std::string& message, int message_ref);
    void execute_change(const std::string& state);
    void process_queue();
    void self_table();

    lua_State* L_ = nullptr;
    ChallengeGraphCode graph_;
    std::shared_ptr<const ChallengeDataProvider> self_;
    std::uint64_t activity_key_ = 0;
    std::map<std::string, std::map<std::string, std::vector<std::string>>> handlers_; // state -> message -> globals
    std::string current_;
    std::uint64_t state_entries_ = 0;
    std::deque<Item> queue_;
    std::map<int, Timer> timers_;
    int timer_counter_ = 0;
    int self_ref_ = -1, vars_ref_ = -1, globals_ref_ = -1, extra_ref_ = -1;
    bool delivering_ = false;
    std::string error_;
    std::vector<std::string> log_;
    std::vector<std::unique_ptr<ChallengeNative>> natives_;
    MissingNative missing_;
    void install_missing_metatables();
};

} // namespace skate3::missions
