// SPDX-License-Identifier: GPL-3.0-only
// The challenge state-graph runtime: TU3's ChallengeRuntime (cStateGraph, cLuaPostOffice, cMessageHandler, the EventSys
// queue the challenge system drains, cChallengeTimerManager, cActivityManager), ported from the trace in
// research/CAREER_STORY.md section 3 (addresses there and in the comments below; RECOVERED unless marked).
//
// The game's own handlers run: `h_<key>(self, message, vars, sharedvars, globalvars)`. This library owns the mechanics
// (states, messages, ChangeState, vars, the data providers behind `self`, timers, the activity lifecycle); what a native
// DOES in the game (HUD, AI, scoring, ...) is bound by the host through `bind`.
#pragma once
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/graph_data.hpp"
#include "skate3/missions/state_graph.hpp"
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

struct lua_State;

namespace skate3::challenge {

// 64-bit FNV-1 (offset 0xCBF29CE484222325, prime 0x100000001B3, h = h * prime ^ byte, no case folding): the run-time key
// of a state name (ChangeState 0x82D05F10, template build 0x82D066E0).
std::uint64_t fnv1_64(std::string_view text);
// EventSys::Hash32 / makehash32 0x82B92B98: Bob Jenkins lookup2 with a = b = 0x9E3779B9, c = 0xABCDEF00. A message's id
// is the hash of its class name ("cMsgStateEnter" -> 0xF0D714B1, "cMsgTimerExpired" -> 0x69572ED6).
std::uint32_t hash32(std::string_view text);
// A number of the enum tables the game gives its scripts: enum_number("eSk8Characters", "Reda") = 30.
std::optional<int> enum_number(std::string_view table, std::string_view name);
// The id of a handler name as the records spell it ("timerexpired"): the retail names are the class name without "cMsg",
// lower-cased, so the id cannot be recomputed from them; this table is filled from the loaded graphs (name -> id).
inline constexpr std::uint32_t kMsgStateEnter = 0xF0D714B1u, kMsgStateExit = 0x67D6355Cu, kMsgRestartChallenge = 0x1CFE4364u,
                               kMsgTerminateChallenge = 0x112AD959u, kMsgTimerExpired = 0x69572ED6u;

struct U64 { std::uint64_t value{}; };              // uint64 userdata (metatable uint64_tMetaTable)
struct LightPointer { const void* pointer{}; };      // lightuserdata
// A message field / native value.
using Value = std::variant<std::monostate, bool, float, std::string, U64, LightPointer>;
struct Message {
    std::uint32_t id{};
    std::vector<std::pair<std::string, Value>> fields; // the Lua `message` table
};

class Runtime;
struct Activity;

// The view a native gets of its call.
class Call {
public:
    Call(lua_State* state, Runtime& runtime) : state_(state), runtime_(runtime) {}
    lua_State* lua() const { return state_; }
    Runtime& runtime() const { return runtime_; }
    int count() const;
    bool is_nil(int index) const;                    // absent or nil (1-based)
    float number(int index, float fallback = 0.f) const;
    int integer(int index, int fallback = 0) const;
    bool boolean(int index, bool fallback = false) const;
    std::string string(int index, std::string_view fallback = {}) const; // numbers convert, as lua_tostring
    std::optional<std::uint64_t> u64(int index) const; // a uint64 userdata
    const void* pointer(int index) const;            // a lightuserdata
    // The activity behind a `self` argument (the userdata the graph passes), else the activity being delivered to.
    Activity* activity(int index = 0) const;
    // The collection behind a RefSpec userdata argument (self.SomeRef), empty when it is not one.
    assets::ChallengeDb::Ref refspec(int index) const;
    // Results: push in order, return the number pushed.
    int push(std::monostate);
    int push(bool value);
    int push(float value);
    int push(int value) { return push(static_cast<float>(value)); }
    int push(std::string_view value);
    int push(const std::string& value) { return push(std::string_view(value)); }
    int push(const char* value) { return push(std::string_view(value)); }
    int push(U64 value);
    int push(LightPointer value);
    int push(const Value& value);
    int push_self(Activity& activity);               // the `self` object of an activity (its records as one table)

private:
    lua_State* state_;
    Runtime& runtime_;
};
using Native = std::function<int(Call&)>;

// One timer of cChallengeTimerManager (0x82D57960): frames, not seconds.
struct Timer {
    int frames{};
    bool countdown{}, remove{}, paused{};
    Activity* owner{}; // AddHUDCountdownTimer / AddCountupTimer track the current activity
};

struct Template {
    missions::GraphDef def;
    std::map<std::uint64_t, std::size_t> states; // FNV(Name) -> def.states index
    const missions::StateDef* global{};
    const missions::StateDef* initial{};
    const missions::StateDef* complete{};
    std::set<std::uint64_t> loaded;              // handler keys whose chunk has run
    const missions::StateDef* find(std::uint64_t key) const;
};

struct Graph {
    std::string name;
    std::uint64_t id{};                // the Lua registry key of `vars` is "0x%016llx" of it
    Template* tmpl{};
    bool active{};
    std::uint64_t current{}, subscribed{};
    Activity* owner{};
    std::function<void(Graph&)> on_complete; // fired when the state named `complete` is entered
    // A world script's graph (world_scripts.hpp): what pushes its `self`, and the registry name of the `sharedvars` its script keeps.
    std::function<int(Call&)> push_self;
    std::string shared;
    std::string state_name() const;
};

struct Activity {
    std::string id;
    ChallengeRecords records;
    Graph graph;
    bool pending_reset{};
};

class Runtime {
public:
    explicit Runtime(const assets::ChallengeDb& db);
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    const assets::ChallengeDb& db() const { return db_; }
    lua_State* lua() const;

    // ---- natives ----------------------------------------------------------------------------------------------
    // Every member TU3 binds (research/TU3_LUA_BINDINGS.tsv) exists from the start as a stub that reports itself once
    // through `log` ("CHALLENGE_NATIVE missing Module.Function") and returns nothing; `bind` replaces one.
    void bind(std::string_view module, std::string_view name, Native native);
    // A constant table (Lua::Binding::BindEnum): Module.Table.Name = value.
    void bind_enum(std::string_view module, std::string_view table, const std::vector<std::pair<std::string, Value>>& values);
    std::vector<std::string> missing_natives() const; // the stubs that were called, "Module.Function"
    std::vector<std::string> unbound(std::string_view module) const; // the module's functions that are still stubs
    std::function<void(std::string_view)> log;        // diagnostics (errors, missing natives, print when tracing)
    bool trace{};                                      // log every delivery, state change and script print

    // ---- activities (cActivityManager) --------------------------------------------------------------------------
    Activity* activity(std::string_view challenge);   // created on first use; nullptr without a record or a state graph
    Activity* main() const { return main_; }
    Activity* current() const { return current_; }     // the activity whose handler is running
    Graph* current_graph() const { return current_graph_; } // the graph whose handler is running (GetActiveStateMachine 0x82C1A918)
    // ---- graphs without an activity (the progression graphs: cObservatoryStategraphEvaluator) -------------------------
    // A graph over a state-graph record; `id` keys its `vars`. Its handlers get an empty table as `self`. Owned by the
    // runtime until remove_graph.
    Graph* add_graph(const assets::ChallengeDb::Ref& record, std::uint64_t id);
    void remove_graph(Graph* graph);
    void start(Graph& graph) { start_graph(graph); }   // sub_82D051A8: active, queued ChangeState("initial")
    void reset(Graph& graph) { reset_graph(graph); }   // sub_82D05250: inactive, unsubscribed, vars cleared
    // The progression Lua's `globalvars`: ONE persistent table for every graph of this runtime (registry
    // "SharedVarsTable_0x%016I64x" of FNV-1-64("cGlobalVarsBuilder_globalvars") = 0xCE5B5265BCF0388C), instead of a fresh
    // table per delivery. The only Lua table TU3 saves.
    bool persistent_globalvars{};
    // The booleans in that table (CompletedFirstFTL ...: all the retail scripts keep there), for the save.
    std::map<std::string, bool> global_flags() const;
    void set_global_flag(const std::string& name, bool value);
    // StartMainChallenge 0x82BD0490: the running main activity goes to the pending-reset list; the new one starts at the
    // next update once `ready_to_start` (the host's sub-controllers, slot 9) allows it: queued ChangeState("initial").
    bool start_main(std::string_view challenge);
    // RestartMainChallenge 0x82BD2008: at the next update `restartchallenge` is delivered synchronously to the main
    // graph (current state + global), unless `no_message`.
    void restart_main(bool no_message = false);
    // cActivityManager::CompleteChallenge 0x82BD2090 (reached from Lua Challenge.CompleteChallenge 0x8283FD00).
    void complete(Activity& activity, int type);
    // sub_82D052D0: synchronous `terminatechallenge`, then pending reset.
    void terminate(Activity& activity);
    std::function<bool(Activity&)> ready_to_start;                       // default: always
    std::function<void(Activity&)> on_run_main;                          // RunMainActivity (slot 6)
    std::function<void(Activity&, int type, bool is_main)> on_complete;  // CompleteChallenge (slot 15)
    std::function<void(Activity&)> on_shutdown;                          // ShutdownActivity (slot 10), before the reset

    // ---- messages -----------------------------------------------------------------------------------------------
    void post(Message message);          // queued (EventSys queue 6), delivered FIFO at the next dispatch
    void send(const Message& message);   // immediate (Hermes::Message::Send): handlers run inside the call
    // One sim frame of the challenge system (0x8285A6D8): pending resets, pending start / restart, timers, then the queue
    // is drained until empty. Not called while the simulation is paused.
    void update();
    void dispatch();
    std::uint64_t frame() const { return frame_; }

    // ---- timers (Lua module ChallengeTimer, 0x82327808) ---------------------------------------------------------
    const std::map<int, Timer>& timers() const { return timers_; }

    // ---- data providers --------------------------------------------------------------------------------------------
    // Pushes `value` (an attribute of `owner`) as TU3's cLuaAttributes::PushAttributeValue does; `element` >= 0 selects an
    // array element.
    void push_attribute(const assets::ChallengeDb::Ref& owner, const assets::AttribValue& value, int element = -1);
    // The element bytes behind a struct lightuserdata handed to a native, with the vault they belong to (for the pointers
    // inside the struct); empty when the pointer is not inside a loaded vault.
    struct Element { std::span<const std::uint8_t> bytes, heap; };
    Element element(const void* pointer) const;
    std::string location_name(const void* pointer) const; // the name in a tLocationID element ("" when there is none)

    struct Impl;
    // internal: called by the Lua trampolines
    void impl_missing(const std::string& name);
    void impl_push_self(Activity& activity);
    void impl_request_state(Graph& graph, std::string_view name);

private:
    friend class Call;
    const assets::ChallengeDb& db_;
    std::unique_ptr<Impl> impl_;
    std::map<std::string, std::unique_ptr<Activity>, std::less<>> activities_;
    std::map<std::string, std::unique_ptr<Template>, std::less<>> templates_;
    std::vector<std::unique_ptr<Graph>> free_graphs_;
    Activity* main_{};
    Activity* current_{};
    Graph* current_graph_{};
    std::vector<Activity*> pending_reset_;
    Activity* pending_start_{};
    bool pending_restart_{}, restart_no_message_{};
    std::multimap<std::uint32_t, Graph*> subscribers_;
    struct ChangeState { Graph* graph{}; std::uint64_t key{}; std::string name; };
    std::deque<std::variant<Message, ChangeState>> queue_;
    std::map<int, Timer> timers_;
    int next_timer_{};
    std::uint64_t frame_{};
    bool dispatching_{};

    Template* get_template(const assets::ChallengeDb::Ref& graph);
    void start_graph(Graph& graph);
    void reset_graph(Graph& graph);
    void subscribe(Graph& graph, std::uint64_t key);
    void unsubscribe(Graph& graph);
    void transition(Graph& graph, std::uint64_t key, const std::string& name);
    void route(const Message& message);
    void deliver(Graph& graph, const Message& message);
    void request_state(Graph& graph, std::string_view name);
    void update_timers();
    void bind_core();
    void report(std::string_view text) const;
};

} // namespace skate3::challenge
