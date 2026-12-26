// SPDX-License-Identifier: GPL-3.0-only
// The retail objective engine (Sk8::Challenge::cChallengeObjectiveGroup / cChallengeObjective, TU3 82C6A9E0-82C76D58) on the game's
// events of each tick. research/OBJECTIVE_ENGINE.md has the rules, their addresses and what is left out.
#include "skate3/missions/runtime.hpp"
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <stdexcept>
#include <utility>

namespace skate3::missions {
namespace {
namespace on = objective_trigger;
struct Group;

// Host natives that are side-effect requests: the scripts ignore their result (ObjectDropper.SetCatalogFilter, Terrain.Lock ...).
// They are recorded for the host and never fail for missing telemetry.
bool request_only(std::string_view key) {
    for (const char* k : {"ObjectDropper.SetCatalogFilter", "ObjectDropper.SetCachedOrientation", "Terrain.Lock", "Terrain.Unlock", "Terrain.UnlockTerrain",
                          "Terrain.LockTerrainPiecesInVolume", "Terrain.CullTerrainPiecesInVolume", "DMOs.ReleaseDMOVolumeTester"})
        if (key == k) return true;
    return false;
}

// One objective's Lua state: its scripts and the `vars` table they share (PushVars 0x82E93068 before each of them).
struct Script {
    struct Function {
        int ref{LUA_NOREF};
        std::string error; // why there is none
    };
    Group& group;
    const std::size_t index; // the objective's place in the group
    lua_State* lua{};
    std::size_t allocated{};
    int budget{}, vars{LUA_NOREF};
    // ClearPersistentData 0x82C75C48: the next script gets an empty table (one that is running keeps the old one and what it writes there is lost).
    bool forget_vars{true};
    bool gap{};         // the running script asked for something the port does not have
    bool points_valid{}; // ObjectivePoints.IsSequenceNewlyCompletePoints for the points script
    Function completion, points;
    std::vector<Function> hints, failures;

    Script(Group&, std::size_t index, const Objective&);
    ~Script() { lua_close(lua); }
    Script(const Script&) = delete;
    Script& operator=(const Script&) = delete;
    PredicateResult run(const Function&, const std::string& name, bool value_on_error);

    static Script& self(lua_State* l) { return *static_cast<Script*>(lua_touserdata(l, lua_upvalueindex(1))); }
    // An error of the port, not of the script (run() gives it no value). No C++ object may be alive in the caller: Lua is built as
    // C, luaL_error longjmps, and MSVC x64 must not unwind that through a frame with C++ EH state.
    static int missing(lua_State* l, const char* what) {
        self(l).gap = true;
        return luaL_error(l, "missing gameplay telemetry %s", what);
    }
    static int flag(lua_State* l, bool value) {
        lua_pushboolean(l, value);
        return 1;
    }
    static int number(lua_State* l, double value) {
        lua_pushnumber(l, static_cast<lua_Number>(value));
        return 1;
    }
    static void* allocate(void* context, void* pointer, std::size_t old_size, std::size_t new_size) {
        auto& p = *static_cast<Script*>(context);
        if (!pointer) old_size = 0;
        if (!new_size) {
            std::free(pointer);
            p.allocated -= old_size;
            return nullptr;
        }
        if (new_size > 8 * 1024 * 1024 || p.allocated - old_size > 8 * 1024 * 1024 - new_size) return nullptr;
        void* result = std::realloc(pointer, new_size);
        if (result) p.allocated = p.allocated - old_size + new_size;
        return result;
    }
    static int init_vars(lua_State* l) {
        luaL_checktype(l, 1, LUA_TTABLE);
        luaL_checktype(l, 2, LUA_TSTRING);
        lua_pushvalue(l, 2);
        lua_rawget(l, 1);
        const bool absent = lua_isnil(l, -1) != 0;
        lua_pop(l, 1);
        if (absent) {
            lua_pushvalue(l, 2);
            lua_pushvalue(l, 3);
            lua_rawset(l, 1);
        }
        return 0;
    }
    static void hook(lua_State* l, lua_Debug*) {
        lua_getfield(l, LUA_REGISTRYINDEX, "mission.predicate");
        auto* p = static_cast<Script*>(lua_touserdata(l, -1));
        lua_pop(l, 1);
        p->budget -= 1000;
        if (p->budget <= 0) {
            p->gap = true;
            luaL_error(l, "mission instruction budget exceeded");
        }
    }
    static NativeValue to_native(lua_State* l, int at) {
        switch (lua_type(l, at)) {
        case LUA_TBOOLEAN: return NativeValue{lua_toboolean(l, at) != 0};
        case LUA_TNUMBER: return NativeValue{static_cast<double>(lua_tonumber(l, at))};
        case LUA_TSTRING: {
            std::size_t n{};
            const char* s = lua_tolstring(l, at, &n);
            return NativeValue{std::string(s, n)};
        }
        case LUA_TTABLE: { // a list argument (SetCatalogFilter({model})): its items joined with ',' (HOST encoding)
            std::string joined;
            const int count = static_cast<int>(lua_objlen(l, at));
            for (int i = 1; i <= count; ++i) {
                lua_rawgeti(l, at, i);
                std::size_t n{};
                if (const char* s = lua_tolstring(l, -1, &n)) {
                    if (!joined.empty()) joined += ',';
                    joined.append(s, n);
                }
                lua_pop(l, 1);
            }
            return NativeValue{joined};
        }
        default: return NativeValue{};
        }
    }
    static void push_native(lua_State* l, const NativeValue& v) {
        if (const auto* b = std::get_if<bool>(&v)) lua_pushboolean(l, *b);
        else if (const auto* n = std::get_if<double>(&v)) lua_pushnumber(l, static_cast<lua_Number>(*n));
        else if (const auto* s = std::get_if<std::string>(&v)) lua_pushlstring(l, s->data(), s->size());
        else if (const auto* t = std::get_if<std::map<std::string, double>>(&v)) {
            lua_newtable(l);
            for (const auto& [k, value] : *t) {
                const auto dot = k.find('.');
                lua_pushlstring(l, k.data(), (std::min)(dot, k.size()));
                if (dot != std::string::npos) { // "pedHandles.": an inner table, "pedHandles.3": its third item
                    lua_pushvalue(l, -1);
                    lua_rawget(l, -3);
                    if (lua_isnil(l, -1)) {
                        lua_pop(l, 1);
                        lua_newtable(l);
                    }
                    if (dot + 1 < k.size()) {
                        lua_pushnumber(l, static_cast<lua_Number>(value));
                        lua_rawseti(l, -2, std::atoi(k.c_str() + dot + 1));
                    }
                } else lua_pushnumber(l, static_cast<lua_Number>(value));
                lua_rawset(l, -3);
            }
        } else lua_pushnil(l);
    }
    // -1 missing telemetry, -2 host exception, else the number of values pushed.
    __declspec(noinline) static int host_call_impl(lua_State*, Script&, const char* key);
    static int host_call(lua_State* l) { // upvalue 2: "Module.Function"
        const char* key = lua_tostring(l, lua_upvalueindex(2));
        const int pushed = host_call_impl(l, self(l), key);
        return pushed >= 0 ? pushed : missing(l, key);
    }
    // A module whose every function is a host native: an __index metamethod hands out a host_call closure per name.
    static int host_index(lua_State* l) {
        luaL_checkstring(l, 2);
        lua_pushvalue(l, lua_upvalueindex(1));
        lua_pushvalue(l, lua_upvalueindex(2));
        lua_pushliteral(l, ".");
        lua_pushvalue(l, 2);
        lua_concat(l, 3);
        lua_pushcclosure(l, host_call, 2);
        lua_pushvalue(l, 2);
        lua_pushvalue(l, -2);
        lua_rawset(l, 1);
        return 1;
    }
    void open(const char* module) { // its table on the stack
        lua_getglobal(lua, module);
        if (!lua_isnil(lua, -1)) return;
        lua_pop(lua, 1);
        lua_newtable(lua);
        lua_pushvalue(lua, -1);
        lua_setglobal(lua, module);
    }
    // A native; `keyed`: its own "Module.Function" is the closure's second upvalue.
    void bind(const char* module, const char* name, lua_CFunction call, bool keyed = false) {
        open(module);
        lua_pushlightuserdata(lua, this);
        if (keyed) lua_pushfstring(lua, "%s.%s", module, name);
        lua_pushcclosure(lua, call, keyed ? 2 : 1);
        lua_setfield(lua, -2, name);
        lua_pop(lua, 1);
    }
    void enumeration(const char* module, const char* name, std::initializer_list<std::pair<const char*, int>> values) {
        open(module);
        lua_newtable(lua);
        for (const auto& [key, value] : values) {
            lua_pushinteger(lua, value);
            lua_setfield(lua, -2, key);
        }
        lua_setfield(lua, -2, name);
        lua_pop(lua, 1);
    }
    void host_module(const char* module) {
        open(module);
        lua_newtable(lua);
        lua_pushlightuserdata(lua, this);
        lua_pushstring(lua, module);
        lua_pushcclosure(lua, host_index, 2);
        lua_setfield(lua, -2, "__index");
        lua_setmetatable(lua, -2);
        lua_pop(lua, 1);
    }
    Function compile(const std::string& name, const std::string& source) {
        Function out;
        if (source.empty()) {
            out.error = "Original script source unavailable";
            return out;
        }
        const std::string wrapper = "return function(vars)\n" + source + "\nend";
        if (luaL_loadbuffer(lua, wrapper.data(), wrapper.size(), name.c_str()) || lua_pcall(lua, 0, 1, 0)) {
            out.error = std::string("compile: ") + lua_tostring(lua, -1);
            lua_settop(lua, 0);
        } else {
            out.ref = luaL_ref(lua, LUA_REGISTRYINDEX);
        }
        return out;
    }
};

template <class T> void keep_last(std::vector<T>& list, const T& value) { // the lists hold 32; the oldest goes
    if (list.size() == 32) list.erase(list.begin());
    list.push_back(value);
}

struct Row {
    const Objective* objective{}; // null: the group's points objective (AddPointsObjective 0x82C6D4D8), which has no script here
    std::unique_ptr<Script> script;
    std::uint32_t triggers{}, mode{};
    ObjectiveStatus status{ObjectiveStatus::disabled};
    int news{}; // mNotifyWindow: for how many more updates its status is news for the goal card
    // What the objective saw while it was Active; ResetObjectiveData 0x82C73EB8 clears it.
    struct Record {
        std::vector<std::uint64_t> volumes, splines; // entered volumes; ground splines (the first 6)
        std::vector<Frame::Trick> tricks;
        std::set<std::pair<int, int>> achievements;
        float sequence_points{}, air_height{}, air_spin{}, grind_last{}, grind_longest{}, grind_sequence{}, pump{};
        int body_flips{}, pushes{};
        bool award_now{}, marker_used{}, marker_set{};
    } record;
    double points{}; // kept by a reset that is not cumulative
    std::string text; // ChangeObjectiveText's, in place of the record's
    int fraction{};  // ObjectiveGameInfo.SetFractionValue
};

struct Tick {
    const Frame& frame;
    std::set<std::uint64_t> inside;
    std::vector<std::uint64_t> entered;
    bool sequence_begin{}, sequence_end{}, bail_begin{}, bailing{}, bail_over{};
};

struct Group {
    static constexpr int completed = -2, nothing = -1; // test(): else the failure that fired
    const Mission& mission;
    std::vector<std::uint32_t> members; // the Mission::objectives, authored order (a repeated goal has its own copy there)
    std::vector<Row> rows;              // the members, then the points objective
    std::uint32_t requirement{};
    bool evaluate{true}, show_hints{true}, show_guides{true};
    const Tick* tick{};
    std::vector<std::size_t> newly; // what the last pass completed
    std::vector<Frame::Trick> sequence_tricks;
    std::string unique_trick;               // AddLastUniqueTrickToList's: the landed sequence's first trick the film has not counted
    std::vector<std::string> unique_tricks;
    std::optional<int> follow_indicator;
    unsigned card_set_ups{};
    std::vector<RuntimeEvent> events;
    std::vector<PredicateResult> results;
    std::vector<std::pair<std::string, std::vector<NativeValue>>> requests;

    Group(const Mission& m, const std::vector<std::uint32_t>& objectives, std::uint32_t points, bool hints) : mission(m), requirement(points) {
        for (const auto i : objectives)
            if (i < m.objectives.size()) members.push_back(i);
        auto list = members;
        // No authored group (a synthetic probe, a definition the packer found no ObjectivesOwned for): every objective is evaluated
        // and only its result reported.
        if (list.empty())
            for (std::uint32_t i = 0; i < m.objectives.size(); ++i) list.push_back(i);
        rows.reserve(list.size() + 1);
        for (const auto i : list) {
            auto& row = rows.emplace_back();
            row.objective = &m.objectives[i];
            row.mode = row.objective->trigger_activation_mode.value_or(0);
            row.triggers = row.objective->triggers.value_or(row.mode == 5 ? on::sequence_complete : on::sequence_complete | on::continuous_standard);
            row.script = std::make_unique<Script>(*this, rows.size() - 1, *row.objective);
        }
        if (requirement) rows.emplace_back().triggers = on::sequence_complete | on::group_objective_complete;
        make(hints);
    }
    bool authored() const { return !members.empty(); }
    bool complete() const {
        return authored() && std::all_of(rows.begin(), rows.end(), [](const Row& row) { return row.status == ObjectiveStatus::complete; });
    }
    double points() const {
        double sum = 0;
        for (const auto& row : rows) sum += row.points;
        return sum;
    }
    // GetNumCompletedObjectives 0x82C6F5A8: the points objective and the ones that count something ("2 of 5") only when asked.
    int num_completed(bool with_points, bool with_fractions) const {
        return static_cast<int>(std::count_if(rows.begin(), rows.end(), [&](const Row& row) {
            return row.status == ObjectiveStatus::complete && (row.objective ? with_fractions || row.objective->checkbox_row : with_points);
        }));
    }

    void report(RuntimeEvent::Kind kind, std::size_t i = 0, int failed_index = 0) {
        RuntimeEvent event;
        event.kind = kind;
        event.index = static_cast<int>(i);
        event.failed_index = failed_index;
        if (rows[i].objective) event.objective = rows[i].objective->name;
        events.push_back(std::move(event));
    }
    void present(std::size_t i, std::string_view source, const std::vector<PresentationEvent>& list) {
        if (list.empty()) return;
        report(RuntimeEvent::Kind::presentation, i);
        events.back().source = source;
        events.back().events = list;
    }
    // SetObjectiveStatus 0x82C73FC8
    void set_status(std::size_t i, ObjectiveStatus status) {
        if (rows[i].status != status) rows[i].news = 60;
        rows[i].status = status;
        if (!rows[i].objective) return;
        if (status == ObjectiveStatus::active) present(i, "activate", rows[i].objective->activation_events);
        else if (status == ObjectiveStatus::complete) present(i, "complete", rows[i].objective->completion_events);
    }
    // ActivateObjective 0x82C75850: every mode but Global (0) waits for its event as Enabled. False: Complete or Failed.
    bool activate(std::size_t i) {
        if (rows[i].status == ObjectiveStatus::disabled) set_status(i, rows[i].mode == 0 ? ObjectiveStatus::active : ObjectiveStatus::enabled);
        return rows[i].status == ObjectiveStatus::active || rows[i].status == ObjectiveStatus::enabled;
    }
    // ActivateObjectives 0x82C6D168 on the challenge's ObjectiveFlow {type, count}: 0 all, 1 the first `count` that are not done
    // (later ones off), 2 the first `count` of the list. The points objective is live in every flow.
    void activate_objectives() {
        const auto count = (std::max)(1u, mission.flow_count);
        std::uint32_t live = 0;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (!rows[i].objective || mission.flow_type == 0) activate(i);
            else if (mission.flow_type == 2) {
                if (i < count) activate(i);
            } else if (live < count) live += activate(i);
            else if (rows[i].status == ObjectiveStatus::active || rows[i].status == ObjectiveStatus::enabled) set_status(i, ObjectiveStatus::disabled);
        }
    }
    // Objectives.ActivateChallengeStartObjectives 0x82C61158: mode 1, whatever the status
    void start() {
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (rows[i].mode == 1) set_status(i, ObjectiveStatus::active);
    }
    static void clear(Row& row, bool cumulative) { // ResetObjectiveData 0x82C73EB8
        row.record = {};
        if (cumulative) row.points = 0;
    }
    void forget(Row& row, bool cumulative) {
        clear(row, cumulative);
        row.fraction = 0;
        if (row.script) row.script->forget_vars = true;
    }
    void reset(bool cumulative) { // ResetObjectives 0x82C6F430
        for (std::size_t i = 0; i < rows.size(); ++i) {
            forget(rows[i], cumulative);
            set_status(i, ObjectiveStatus::disabled);
        }
        unique_trick.clear();
        unique_tricks.clear();
        activate_objectives();
        ++card_set_ups;
    }
    void reset_one(std::size_t i, bool cumulative, bool status) { // ResetObjective 0x82C6F4D0: the vars stay
        if (i >= rows.size()) return;
        if (status) { // ResetObjectiveStatus 0x82C75740: done or failed, it is live again
            rows[i].fraction = 0;
            if (rows[i].status != ObjectiveStatus::disabled) set_status(i, rows[i].mode == 0 ? ObjectiveStatus::active : ObjectiveStatus::enabled);
        }
        clear(rows[i], cumulative);
        activate_objectives();
    }
    void reset_running() { // 0x82C6D460: the running objectives forget what they saw (a marker, a bail that is over)
        for (auto& row : rows)
            if (row.status == ObjectiveStatus::active) forget(row, true);
    }
    void make(bool hints, bool guides = true) {
        show_hints = hints;
        show_guides = guides;
        evaluate = true;
        sequence_tricks.clear();
        events.clear();
        for (auto& row : rows) {
            row.text.clear();
            row.status = ObjectiveStatus::disabled;
            row.news = 0;
        }
        reset(true);
    }

    bool run(std::size_t i, const Script::Function& function, const std::string& name, bool value_on_error = false) {
        auto result = rows[i].script->run(function, name, value_on_error);
        const bool value = result.value.value_or(false);
        result.hint = &function != &rows[i].script->completion;
        if (!result.hint) results[i] = std::move(result);
        else results.push_back(std::move(result));
        return value;
    }
    // ExecuteHintObjectives 0x82C755B8: the first that returns true starts its presentation; a hint never fails the objective.
    void hints(std::size_t i) {
        const auto& list = rows[i].objective->hints;
        for (std::size_t k = 0; show_hints && k < list.size(); ++k)
            if (run(i, rows[i].script->hints[k], list[k].name)) return present(i, list[k].name, list[k].events);
    }
    // EvaluateFailureObjectives 0x82C75490: first those with events of their own; a failure's index counts its own kind.
    int failures(std::size_t i) {
        const auto& objective = *rows[i].objective;
        for (const bool own : {true, false})
            for (std::size_t k = 0, place = 0; k < objective.failures.size(); ++k) {
                const auto& failure = objective.failures[k];
                if (failure.own_events != own) continue;
                if (run(i, rows[i].script->failures[k], failure.name)) {
                    present(i, own ? std::string_view(failure.name) : "failed", own ? failure.events : objective.failure_events);
                    return static_cast<int>(place);
                }
                ++place;
            }
        return nothing;
    }
    // GetObjectiveFailureHALText 0x82C61668: an objective without plain failures uses the ones with events.
    std::string failure_text(std::size_t i, std::size_t place) const {
        if (i >= rows.size() || !rows[i].objective) return {};
        const auto& list = rows[i].objective->failures;
        const bool own = std::all_of(list.begin(), list.end(), [](const auto& failure) { return failure.own_events; });
        for (const auto& failure : list)
            if (failure.own_events == own && place-- == 0) return failure.text;
        return {};
    }
    // DoFullCompletionTest 0x82C752A8
    int test(std::size_t i) {
        auto& row = rows[i];
        if (!row.objective) return points() >= requirement ? completed : nothing;
        const bool first = row.objective->hints_first;
        int failed = nothing;
        if (first) {
            hints(i);
            failed = failures(i);
        }
        const bool done = failed == nothing && run(i, row.script->completion, row.objective->name, true);
        if (!first && !done) {
            hints(i);
            failed = failures(i);
        }
        if (std::exchange(row.record.award_now, false) && tick->frame.sequence_completed.value_or(false)) row.points += tick->frame.sequence_score;
        return done ? completed : failed;
    }
    void finish(std::size_t i) {
        set_status(i, ObjectiveStatus::complete);
        if (rows[i].objective && rows[i].objective->master)
            for (std::size_t k = 0; k < rows.size(); ++k)
                if (rows[k].status != ObjectiveStatus::complete) {
                    set_status(k, ObjectiveStatus::complete);
                    newly.push_back(k);
                }
        newly.push_back(i);
        if (rows[i].objective || requirement) report(RuntimeEvent::Kind::complete, i);
    }
    void after_completion() { // OnObjectiveCompleted 0x82C6F7D8
        if (newly.empty()) return;
        if (complete()) report(RuntimeEvent::Kind::all_complete);
        activate_objectives();
    }
    // EvaluateCompletionObjetive 0x82C6E4B0: the Active objectives that asked for one of `events`, in order.
    bool pass(std::uint32_t events_now) {
        newly.clear();
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].status != ObjectiveStatus::active || !(rows[i].triggers & events_now)) continue;
            const int outcome = test(i);
            if (outcome == nothing || !authored()) continue;
            if (outcome == completed) finish(i);
            else report(RuntimeEvent::Kind::failed, i, outcome);
        }
        after_completion();
        // the banked score is all that is missing, and this was the pass that could have reached it
        if (newly.empty() && (events_now & on::group_objective_complete) && !rows.back().objective && rows.back().status != ObjectiveStatus::complete &&
            std::all_of(rows.begin(), rows.end() - 1, [](const Row& row) { return row.status == ObjectiveStatus::complete; }))
            report(RuntimeEvent::Kind::not_enough_points);
        return !newly.empty();
    }
    void run_events(std::uint32_t events_now) {
        if (pass(events_now)) pass(on::group_objective_complete);
    }
    // EvaluatePointsValid 0x82C6F2B8: `points` count for each objective whose PointsValid script says so: a running one, or one of `newly`.
    void count_points(double points, bool sequence) {
        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto& row = rows[i];
            const bool just = std::find(newly.begin(), newly.end(), i) != newly.end();
            if (!row.objective || (row.status != ObjectiveStatus::active && !(just && row.status == ObjectiveStatus::complete))) continue;
            row.script->points_valid = sequence && just;
            // (an old bundle has no points script: what completed on the landed sequence counts)
            if (row.objective->points_valid.empty() ? !row.objective->triggers && row.script->points_valid : run(i, row.script->points, row.objective->name + " points")) {
                row.points += points;
                if (points > 0) report(RuntimeEvent::Kind::points_added, i);
            }
        }
    }

    template <class F> void record(F&& write) {
        for (auto& row : rows)
            if (row.status == ObjectiveStatus::active) write(row.record);
    }
    void update(const Tick& t) {
        tick = &t;
        for (auto& row : rows)
            if (row.news > 0 && --row.news == 0) ++card_set_ups; // cChallengeObjective::Update 0x82C75D30
        const Frame& f = t.frame;
        const bool used_marker = f.used_session_marker.value_or(false), set_marker = f.set_session_marker.value_or(false);
        const bool reset_on_marker = used_marker && mission.reset_objectives_on_session_marker, reset_on_bail = t.bail_over && mission.reset_objectives_on_wipeout;
        results.clear();
        for (const auto& row : rows)
            if (row.objective) results.push_back({row.objective->name, std::nullopt, {}, false});
        if (!evaluate) { // the group sees no event, but these two reset it all the same (0x82C722A0, 0x82C71D20)
            if (reset_on_marker || reset_on_bail) reset_running();
            return;
        }
        // the events in the order the simulation sends them (82DF18B0)
        for (const auto volume : t.entered) {
            record([&](auto& r) { keep_last(r.volumes, volume); });
            run_events(on::trigger_enter);
        }
        if (f.pushes) record([&](auto& r) { r.pushes += f.pushes; });
        if (f.grind)
            record([&](auto& r) {
                r.grind_last = f.grind->length;
                r.grind_longest = (std::max)(r.grind_longest, f.grind->length);
                r.grind_sequence += f.grind->length;
                for (const auto spline : f.grind->splines)
                    if (r.splines.size() < 6 && std::find(r.splines.begin(), r.splines.end(), spline) == r.splines.end()) r.splines.push_back(spline);
            });
        if (f.air) {
            record([&](auto& r) {
                r.air_height = f.air->height;
                r.air_spin = f.air->spin_degrees;
                r.body_flips = f.air->body_flips;
                r.achievements.insert(f.air->achievements.begin(), f.air->achievements.end());
            });
            run_events(on::air_complete);
        }
        for (const auto& trick : f.tricks) {
            record([&](auto& r) { keep_last(r.tricks, trick); });
            if (!mission.unique_trick_group.empty() && sequence_tricks.size() < 12) sequence_tricks.push_back(trick);
        }
        if (t.sequence_begin) // OnSequenceBegin 0x82C6DA68
            for (std::size_t i = 0; i < rows.size(); ++i) {
                auto& r = rows[i].record;
                r.grind_longest = r.grind_sequence = r.sequence_points = 0;
                if (rows[i].mode != 5 || rows[i].status != ObjectiveStatus::enabled) continue;
                set_status(i, ObjectiveStatus::active);
                r.volumes.assign(t.inside.begin(), t.inside.end()); // GetAllCurrentlyCollidingTriggers 0x82C75960
            }
        if (t.sequence_end) { // OnSequenceComplete 0x82C6DB50
            if (f.sequence_completed.value_or(false)) {
                record([&](auto& r) { r.sequence_points = f.sequence_score; });
                unique_trick.clear();
                for (const auto& trick : sequence_tricks)
                    if (unique_tricks.size() < 32 && trick.groups.contains(mission.unique_trick_group) && std::find(unique_tricks.begin(), unique_tricks.end(), trick.name) == unique_tricks.end()) {
                        unique_trick = trick.name;
                        break;
                    }
                const bool some = pass(on::sequence_complete);
                count_points(f.sequence_score, true);
                if (some) pass(on::group_objective_complete);
            }
            for (std::size_t i = 0; i < rows.size(); ++i) // landed or not, an objective of one sequence (mode 5) waits for the next
                if (rows[i].mode == 5 && rows[i].status == ObjectiveStatus::active) {
                    rows[i].record.tricks.clear();
                    set_status(i, ObjectiveStatus::enabled);
                }
            sequence_tricks.clear();
        }
        if (f.points_awarded > 0) { // PointsAwardedMsg 0x82C71ED8
            newly.clear();
            count_points(f.points_awarded, false);
        }
        if (t.bail_over) { // OnWipeoutOver 0x82C6D890
            newly.clear();
            count_points(f.bail_score, false);
            run_events(on::wiped_out);
            for (std::size_t i = 0; i < rows.size(); ++i)
                if (rows[i].mode == 4 && rows[i].status == ObjectiveStatus::active) set_status(i, ObjectiveStatus::enabled);
            if (reset_on_bail) reset_running();
        }
        if (t.bail_begin) // WipeoutMsg 0x82C71BD8
            for (std::size_t i = 0; i < rows.size(); ++i) {
                if (rows[i].status != ObjectiveStatus::enabled) continue;
                if (rows[i].mode == 4) {
                    set_status(i, ObjectiveStatus::active);
                    rows[i].record.volumes.assign(t.inside.begin(), t.inside.end());
                }
                if ((rows[i].triggers & on::continuous_wipeout) && rows[i].script) rows[i].script->forget_vars = true;
            }
        if (f.pump)
            for (auto& row : rows)
                if (row.status == ObjectiveStatus::active || *f.pump == 0.f) row.record.pump = *f.pump;
        if (set_marker) {
            record([](auto& r) { r.marker_set = true; });
            run_events(on::session_marker_set);
        }
        if (used_marker) {
            record([](auto& r) { r.marker_used = true; });
            run_events(on::session_marker_set);
            if (reset_on_marker) reset_running();
        }
        // Update 0x82C6F998: every tick; the wipeout pass is the story Hall of Meat's (ChallengeType 31)
        run_events(on::continuous_standard | (mission.challenge_type == 31 && (t.bailing || t.bail_over) ? on::continuous_wipeout : 0u));
        for (auto& row : rows) row.record.marker_set = row.record.marker_used = false;
    }
};

// ---------------------------------------------------------------------------------------------------------------- natives
const Frame& frame(lua_State* l) { return Script::self(l).group.tick->frame; }
Row& row(lua_State* l) { return Script::self(l).group.rows[Script::self(l).index]; }
int known(lua_State* l, const std::optional<bool>& value, const char* what) { return value ? Script::flag(l, *value) : Script::missing(l, what); }
bool in_group(const std::vector<Frame::Trick>& tricks, const char* group) {
    return std::any_of(tricks.begin(), tricks.end(), [&](const auto& trick) { return trick.groups.contains(group); });
}
bool named(const std::vector<Frame::Trick>& tricks, std::string_view name) {
    return std::any_of(tricks.begin(), tricks.end(), [&](const auto& trick) { return trick.name == name; });
}
// The trigger volume a script names by its decimal id (the second argument is only the editor's label: TU3 looks at the id alone, and
// some DLC records carry another district's label). 0: a number instead of a string (photo_dwtn_02's hints), which no volume matches
// in TU3 either: its float loses the id's low digits.
std::uint64_t volume(lua_State* l) {
    if (lua_type(l, 1) == LUA_TNUMBER) return 0;
    std::uint64_t id{};
    std::size_t length{};
    const char* text = luaL_checklstring(l, 1, &length);
    const auto parsed = std::from_chars(text, text + length, id);
    auto& script = Script::self(l);
    if (parsed.ec != std::errc{} || parsed.ptr != text + length) {
        script.gap = true;
        luaL_error(l, "invalid decimal trigger GUID");
    }
    const auto& volumes = script.group.mission.volumes;
    const auto found = std::find_if(volumes.begin(), volumes.end(), [&](const Volume& v) { return v.id == id; });
    // An id without a trigger record (ftl_indu_02's failure and tut_sksc_02's hints name some) is a volume nobody is ever in.
    if (found != volumes.end() && !found->supported) {
        script.gap = true;
        luaL_error(l, "authored trigger query disabled: %s", found->unsupported_reason.c_str());
    }
    return id;
}
std::size_t place(lua_State* l) { // Flow's objective index, from 0
    const auto index = luaL_checkinteger(l, 1);
    if (index < 0 || static_cast<std::size_t>(index) >= Script::self(l).group.rows.size()) {
        Script::self(l).gap = true;
        luaL_error(l, "objective index out of range");
    }
    return static_cast<std::size_t>(index);
}
bool option(lua_State* l, int at, bool fallback) { return lua_isnoneornil(l, at) ? fallback : lua_toboolean(l, at) != 0; }

struct Native {
    const char *module, *name;
    lua_CFunction call;
};
using S = Script;
const Native natives[]{
    {"ObjectiveLocomotion", "IsInSequence", [](lua_State* l) { return known(l, frame(l).in_sequence, "IsInSequence"); }},
    {"ObjectiveLocomotion", "SequenceCompleted", [](lua_State* l) { return known(l, frame(l).sequence_completed, "SequenceCompleted"); }},
    {"ObjectiveLocomotion", "WentOffBoard", [](lua_State* l) { return known(l, frame(l).went_off_board, "WentOffBoard"); }},
    {"ObjectiveLocomotion", "GetNumPushes", [](lua_State* l) { return S::number(l, row(l).record.pushes); }},
    {"ObjectiveLocomotion", "GetPumpingAcceleration", [](lua_State* l) { return S::number(l, row(l).record.pump); }},
    {"Wipeout", "IsWipingOut", [](lua_State* l) { return known(l, frame(l).wiping_out, "IsWipingOut"); }},
    {"ObjectiveSessionMarker", "JustUsedSessionMarker", [](lua_State* l) { return S::flag(l, row(l).record.marker_used); }},
    {"ObjectiveSessionMarker", "JustSetSessionMarker", [](lua_State* l) { return S::flag(l, row(l).record.marker_set); }},
    {"ObjectiveTrigger", "IsInVolume", [](lua_State* l) { return S::flag(l, S::self(l).group.tick->inside.contains(volume(l))); }},
    {"ObjectiveTrigger", "EnteredVolume", // 0x82C65438: since the objective went live
     [](lua_State* l) {
         const auto id = volume(l);
         const auto& list = row(l).record.volumes;
         return S::flag(l, std::find(list.begin(), list.end(), id) != list.end());
     }},
    {"Tricks", "DidSpecificTrick", [](lua_State* l) { return S::flag(l, named(row(l).record.tricks, luaL_checkstring(l, 1))); }},
    {"Tricks", "DidSpecificTrickThisFrame", [](lua_State* l) { return S::flag(l, named(frame(l).tricks, luaL_checkstring(l, 1))); }},
    {"Tricks", "DidSpecificTrickGroup", [](lua_State* l) { return S::flag(l, in_group(row(l).record.tricks, luaL_checkstring(l, 1))); }},
    {"Tricks", "DidSpecificTrickGroupThisFrame", [](lua_State* l) { return S::flag(l, in_group(frame(l).tricks, luaL_checkstring(l, 1))); }},
    {"Tricks", "GetNumTricksDoneInTrickGroup",
     [](lua_State* l) {
         const char* group = luaL_checkstring(l, 1);
         const auto& list = row(l).record.tricks;
         return S::number(l, static_cast<double>(std::count_if(list.begin(), list.end(), [&](const auto& trick) { return trick.groups.contains(group); })));
     }},
    {"Grind", "GetLastGrindLength", [](lua_State* l) { return S::number(l, row(l).record.grind_last); }},
    {"Grind", "GetMaxGrindLengthInSequence", [](lua_State* l) { return S::number(l, row(l).record.grind_longest); }},
    {"Grind", "GetTotalGrindLengthInSequence", [](lua_State* l) { return S::number(l, row(l).record.grind_sequence); }},
    {"Grind", "DidSpecificGrind", // 0x82C65A68 compares the ids as the floats a script's number is
     [](lua_State* l) {
         const auto wanted = static_cast<float>(luaL_checknumber(l, 1));
         const auto& list = row(l).record.splines;
         return S::flag(l, std::any_of(list.begin(), list.end(), [&](auto id) { return static_cast<float>(id) == wanted; }));
     }},
    {"ObjectiveAir", "GetDegreesOfSpin", [](lua_State* l) { return S::number(l, row(l).record.air_spin); }},
    {"ObjectiveAir", "GetNumBodyFlips", [](lua_State* l) { return S::number(l, row(l).record.body_flips); }},
    {"ObjectiveAir", "GetAirHeight", [](lua_State* l) { return S::number(l, row(l).record.air_height); }},
    {"ObjectiveContextual", "DidAchievement",
     [](lua_State* l) {
         const int entity = static_cast<int>(luaL_checkinteger(l, 1)), type = static_cast<int>(luaL_checkinteger(l, 2));
         return S::flag(l, row(l).record.achievements.contains({entity, type}));
     }},
    {"ObjectivePoints", "GetSequencePoints", [](lua_State* l) { return S::number(l, row(l).record.sequence_points); }},
    {"ObjectivePoints", "GetFinishedSequenceScore", [](lua_State* l) { return S::number(l, frame(l).sequence_completed.value_or(false) ? frame(l).sequence_score : 0.f); }},
    {"ObjectivePoints", "GetAccumulatedPoints", [](lua_State* l) { return S::number(l, row(l).points); }},
    {"ObjectivePoints", "GetGroupPointsRequirement", [](lua_State* l) { return S::number(l, S::self(l).group.requirement); }},
    {"ObjectivePoints", "IsSequenceNewlyCompletePoints", [](lua_State* l) { return S::flag(l, S::self(l).points_valid); }},
    {"ObjectivePoints", "AwardSequencePointsImmediately",
     [](lua_State* l) {
         row(l).record.award_now = lua_toboolean(l, 1) != 0;
         return 0;
     }},
    {"ObjectiveInfo", "GetTotalNumCompletedObjectives", [](lua_State* l) { return S::number(l, S::self(l).group.num_completed(option(l, 1, true), option(l, 2, true))); }},
    {"ObjectiveInfo", "NumUniqueTrickDone", [](lua_State* l) { return S::number(l, static_cast<double>(S::self(l).group.unique_tricks.size() + !S::self(l).group.unique_trick.empty())); }},
    {"ObjectiveGameInfo", "SetFractionValue",
     [](lua_State* l) {
         row(l).fraction = static_cast<int>(luaL_optinteger(l, 1, 0));
         return 0;
     }},
    {"Leader", "AddFollowIndicator",
     [](lua_State* l) {
         S::self(l).group.follow_indicator = static_cast<int>(luaL_checkinteger(l, 1));
         return 0;
     }},
    {"Leader", "RemoveFollowIndicator",
     [](lua_State* l) {
         S::self(l).group.follow_indicator.reset();
         return 0;
     }},
    {"Leader", "GetDistanceToSkater", [](lua_State* l) { return frame(l).distance_to_leader ? S::number(l, *frame(l).distance_to_leader) : S::missing(l, "GetDistanceToSkater"); }},
    {"Leader", "GetDistanceToNearestAISkater",
     [](lua_State* l) { return frame(l).distance_to_nearest_ai_skater ? S::number(l, *frame(l).distance_to_nearest_ai_skater) : S::missing(l, "GetDistanceToNearestAISkater"); }},
    {"Flow", "GetObjectiveStatus", [](lua_State* l) { return S::number(l, static_cast<double>(S::self(l).group.rows[place(l)].status)); }},
    {"Flow", "ActivateObjective", [](lua_State* l) { return S::flag(l, S::self(l).group.activate(place(l))); }},
    {"Flow", "DeactivateObjective",
     [](lua_State* l) {
         auto& group = S::self(l).group;
         const auto i = place(l);
         if (group.rows[i].status == ObjectiveStatus::active || group.rows[i].status == ObjectiveStatus::enabled) group.set_status(i, ObjectiveStatus::disabled);
         return 0;
     }},
    {"Flow", "ResetObjective",
     [](lua_State* l) {
         S::self(l).group.reset_one(place(l), true, true);
         return 0;
     }},
    {"Reset", "ResetAllObjectives",
     [](lua_State* l) {
         S::self(l).group.reset(option(l, 1, true));
         return 0;
     }},
    {"Reset", "FailAllObjectives", // FailAllObjectiveStatus 0x82C6F540
     [](lua_State* l) {
         auto& group = S::self(l).group;
         for (std::size_t i = 0; i < group.rows.size(); ++i)
             if (group.rows[i].status != ObjectiveStatus::disabled) group.set_status(i, ObjectiveStatus::failed);
         return 0;
     }},
    // DMOs / WorldScripting.CreateGuid("decimal"): the GUID token itself (HOST). DMOs.InvalidTesterID (0x82C649F0): the sentinel is HOST.
    {"DMOs", "CreateGuid", [](lua_State* l) { return luaL_checkstring(l, 1), lua_pushvalue(l, 1), 1; }},
    {"WorldScripting", "CreateGuid", [](lua_State* l) { return luaL_checkstring(l, 1), lua_pushvalue(l, 1), 1; }},
    {"DMOs", "InvalidTesterID", [](lua_State* l) { return S::number(l, -1); }},
};
// Answered from Frame::values and Frame::memberships by "Module.Function" (upvalue 2).
const std::pair<const char*, const char*> value_natives[]{
    {"Grind", "IsGrinding"},
    {"Gesture", "IsGesturing"},
    {"Manual", "IsManualing"}, {"Manual", "IsNoseManualing"}, {"Manual", "IsTailManualing"},
    {"Manual", "ManualDistance"}, {"Manual", "ManualTime"}, {"Manual", "NoseManualTime"}, {"Manual", "TailManualTime"},
    {"ObjectiveAir", "AirCompleted"}, {"ObjectiveAir", "GetCurrentDegreesOfSpin"}, {"ObjectiveAir", "GetTimeToGrind"},
    {"ObjectiveGameInfo", "IsOnlineGame"},
    {"ObjectiveLocomotion", "IsOffBoard"}, {"ObjectiveLocomotion", "IsOnBoard"}, {"ObjectiveLocomotion", "IsOnGround"}, {"ObjectiveLocomotion", "IsInAir"},
    {"ObjectiveLocomotion", "GetSpeed"}, {"ObjectiveLocomotion", "IsLastPumpUserControlled"},
    {"Stance", "IsFakie"}, {"Stance", "IsSwitch"}, {"Stance", "IsRegular"}, {"Stance", "IsGoofy"},
    {"Wipeout", "IsWipeoutOver"}};
int value_native(lua_State* l) {
    const char* key = lua_tostring(l, lua_upvalueindex(2));
    const auto it = frame(l).values.find(key);
    if (it == frame(l).values.end()) return Script::missing(l, key);
    return frame(l).booleans.contains(key) ? Script::flag(l, it->second != 0.0) : Script::number(l, it->second);
}
int member_native(lua_State* l) {
    const char* key = lua_tostring(l, lua_upvalueindex(2));
    const auto it = frame(l).memberships.find(key);
    return it == frame(l).memberships.end() ? Script::missing(l, key) : Script::flag(l, it->second.contains(luaL_checkstring(l, 1)));
}

int Script::host_call_impl(lua_State* l, Script& script, const char* key) {
    try {
        std::vector<NativeValue> args;
        for (int i = 1, n = lua_gettop(l); i <= n; ++i) args.push_back(to_native(l, i));
        const bool request = request_only(key);
        if (request) script.group.requests.emplace_back(key, args);
        std::optional<NativeValue> value;
        if (frame(l).host) value = frame(l).host(key, args);
        if (!value) return request ? 0 : -1;
        push_native(l, *value);
        return 1;
    } catch (...) {
        return -2;
    }
}

Script::Script(Group& g, std::size_t i, const Objective& objective) : group(g), index(i) {
    lua = lua_newstate(allocate, this);
    if (!lua) throw std::runtime_error("Cannot create mission Lua state");
    lua_pushlightuserdata(lua, this);
    lua_setfield(lua, LUA_REGISTRYINDEX, "mission.predicate");
    for (const auto library : {luaopen_base, luaopen_table, luaopen_string, luaopen_math}) { // one hint prints (tut_sksc_07_0_5)
        lua_pushcfunction(lua, library);
        lua_call(lua, 0, 0);
    }
    lua_pushcfunction(lua, init_vars);
    lua_setglobal(lua, "InitVars");
    for (const auto& native : natives) bind(native.module, native.name, native.call);
    for (const auto& [module, name] : value_natives) bind(module, name, value_native, true);
    for (const char* name : {"BeganTrick", "BeganTrickGroup"}) bind("Tricks", name, member_native, true);
    // The game answers these by name (Frame::host): the park and its props, the photographer, the pad, the bail, one pedestrian.
    bind("Grind", "IsGrindingGUID", host_call, true);
    bind("ObjectiveAir", "IsDoingSpecificBoardAdjust", host_call, true);
    for (const char* name : {"AnywherePhoto", "DMOs", "Dmo", "Input", "ObjectDropper", "ObjectiveHOM", "Pedestrian", "Terrain", "WorldScripting"}) host_module(name);
    enumeration("Flow", "eObjectiveStatus", {{"Disabled", 1}, {"Enabled", 2}, {"Active", 4}, {"Complete", 8}, {"Failed", 16}});
    // RECOVERED key enums (research/TU3_LUA_ENUMS.tsv). EEntityType: the props' part, the numbers db.big's scoring_entities records hold.
    enumeration("ObjectiveContextual", "EEntityType", {{"Barrier", 21}, {"Bench", 22}, {"Box", 23}, {"Chair", 24}, {"Dumpster", 25}, {"GarbageBin", 26}, {"Keg", 27}, {"Mailbox", 28}, {"ManniePad", 29},
                                                       {"NewspaperBox", 30}, {"OilDrum", 31}, {"Planter", 32}, {"Pylon", 33}, {"QuarterPipe", 34}, {"Rail", 35}, {"Ramp", 36}, {"Table", 37}});
    enumeration("ObjectiveContextual", "eContextualAchievementType", {{"AirOnto", 0}, {"AirOff", 1}, {"AirOver", 2}, {"Grind", 3}});
    enumeration("ObjectiveHOM", "EBoneIndex", {{"NECK1", 0}, {"NECK", 1}, {"LEFTHAND", 2}, {"LEFTFOREARM", 3}, {"LEFTARM", 4}, {"LEFTSHOULDER", 5}, {"RIGHTHAND", 6}, {"RIGHTFOREARM", 7}, {"RIGHTARM", 8},
                                               {"RIGHTSHOULDER", 9}, {"SPINE3", 10}, {"SPINE2", 11}, {"SPINE1", 12}, {"SPINE", 13}, {"LEFTTOEBASE", 14}, {"LEFTFOOT", 15}, {"LEFTLEG", 16}, {"LEFTUPLEG", 17},
                                               {"RIGHTTOEBASE", 18}, {"RIGHTFOOT", 19}, {"RIGHTLEG", 20}, {"RIGHTUPLEG", 21}, {"HIPS", 22}, {"FACE", 23}, {"GROIN", 24}});
    enumeration("ObjectiveHOM", "EDamageLevel", {{"Scrape", 0}, {"Bruise", 1}, {"Sprain", 2}, {"Dislocate", 3}, {"BreakPart", 4}, {"BreakAll", 5}});
    enumeration("ObjectiveHOM", "EWipeoutBodyTweakIndex", {{"Cannonball", 0}, {"SwanDive", 1}, {"Judokick", 2}, {"Tweak4", 3}});
    enumeration("Pedestrian", "ePedestrianState", {{"Idle", 0}, {"KnockDown", 1}});
    completion = compile(objective.name, objective.source);
    if (!objective.points_valid.empty()) points = compile(objective.name + " points", objective.points_valid);
    for (const auto& hint : objective.hints) hints.push_back(compile(hint.name, hint.source));
    for (const auto& failure : objective.failures) failures.push_back(compile(failure.name, failure.source));
}

// ExecuteScript 0x82C75EC8: a script that does not compile, fails or gives something else than a boolean counts as its handler's
// ValueOnError (true for a completion script). What only the port lacks has no value.
PredicateResult Script::run(const Function& function, const std::string& name, bool value_on_error) {
    PredicateResult result;
    result.objective = name;
    if (function.ref == LUA_NOREF) {
        result.error = function.error;
        if (result.error.starts_with("compile")) result.value = value_on_error;
        return result;
    }
    lua_settop(lua, 0);
    if (std::exchange(forget_vars, false)) {
        luaL_unref(lua, LUA_REGISTRYINDEX, vars);
        lua_newtable(lua);
        vars = luaL_ref(lua, LUA_REGISTRYINDEX);
    }
    gap = false;
    budget = 100000;
    lua_rawgeti(lua, LUA_REGISTRYINDEX, function.ref);
    lua_rawgeti(lua, LUA_REGISTRYINDEX, vars);
    lua_sethook(lua, hook, LUA_MASKCOUNT, 1000);
    const int error = lua_pcall(lua, 1, 1, 0);
    lua_sethook(lua, nullptr, 0, 0);
    if (!error && lua_isboolean(lua, -1)) {
        result.value = lua_toboolean(lua, -1) != 0;
    } else {
        const char* text = error ? lua_tostring(lua, -1) : nullptr;
        result.error = text ? text : "the script did not return a boolean";
        // every native the retail scripts call exists in TU3: one that is not there is the port's gap too
        const bool native = result.error.find("attempt to call") != std::string::npos || result.error.find("attempt to index global") != std::string::npos;
        if (!gap && !native && error != LUA_ERRMEM) result.value = value_on_error;
    }
    lua_settop(lua, 0);
    return result;
}
} // namespace

struct ObjectiveRuntime::Impl {
    const Mission definition;
    std::vector<std::unique_ptr<Group>> groups; // the Owned group, then the Kill It groups
    // The last tick. What begins and ends is the same for every group, also for one whose evaluation is off.
    std::set<std::uint64_t> inside;
    std::optional<Point> position;
    bool in_sequence{}, wiping_out{}, bailing{};

    explicit Impl(const Mission& mission) : definition(mission) {
        groups.push_back(std::make_unique<Group>(definition, definition.owned_objectives, definition.owned_point_requirement, true));
        for (const auto& group : definition.killed_it_groups)
            if (!group.objectives.empty()) groups.push_back(std::make_unique<Group>(definition, group.objectives, group.point_requirement, false));
        for (auto& group : groups) group->start(); // the host's own flow has no countdown to wait for
    }
    Group* at(std::size_t group) const { return group < groups.size() ? groups[group].get() : nullptr; }
};
ObjectiveRuntime::ObjectiveRuntime(const Mission& m) : impl_(std::make_unique<Impl>(m)) {}
ObjectiveRuntime::~ObjectiveRuntime() = default;
ObjectiveRuntime::ObjectiveRuntime(ObjectiveRuntime&&) noexcept = default;
ObjectiveRuntime& ObjectiveRuntime::operator=(ObjectiveRuntime&&) noexcept = default;
const Mission& ObjectiveRuntime::mission() const { return impl_->definition; }
void ObjectiveRuntime::reset() { impl_ = std::make_unique<Impl>(impl_->definition); }
std::optional<int> ObjectiveRuntime::follow_indicator() const { return impl_->groups[0]->follow_indicator; }
ObjectiveStatus ObjectiveRuntime::status(std::size_t objective, bool killed_it) const {
    if (const auto* group = impl_->at(killed_it ? 1 : 0))
        for (std::size_t i = 0; i < group->members.size(); ++i)
            if (group->members[i] == objective) return group->rows[i].status;
    return ObjectiveStatus::disabled;
}
bool ObjectiveRuntime::group_complete() const { return impl_->groups[0]->complete(); }
bool ObjectiveRuntime::killed_it_complete() const {
    return std::any_of(impl_->groups.begin() + 1, impl_->groups.end(), [](const auto& group) { return group->complete(); });
}
std::vector<RuntimeEvent> ObjectiveRuntime::take_events() {
    for (std::size_t i = 1; i < impl_->groups.size(); ++i) impl_->groups[i]->events.clear();
    return take_group_events(0);
}
std::vector<std::pair<std::string, std::vector<NativeValue>>> ObjectiveRuntime::take_requests() {
    std::vector<std::pair<std::string, std::vector<NativeValue>>> all;
    for (const auto& group : impl_->groups)
        for (auto& request : std::exchange(group->requests, {})) all.push_back(std::move(request));
    return all;
}
bool ObjectiveRuntime::force_next(bool killed_it) {
    if (const auto* group = impl_->at(killed_it ? 1 : 0))
        for (std::size_t i = 0; group->authored() && i < group->rows.size(); ++i)
            if (group->rows[i].status == ObjectiveStatus::active || group->rows[i].status == ObjectiveStatus::enabled) {
                set_group_status(killed_it ? 1 : 0, i, ObjectiveStatus::complete);
                return true;
            }
    return false;
}
// ==== career story ==== group-level access (runtime.hpp)
std::size_t ObjectiveRuntime::group_count() const { return impl_->groups.size(); }
const std::vector<std::uint32_t>& ObjectiveRuntime::group_objectives(std::size_t group) const {
    static const std::vector<std::uint32_t> none;
    const auto* g = impl_->at(group);
    return g ? g->members : none;
}
std::size_t ObjectiveRuntime::group_size(std::size_t group) const {
    const auto* g = impl_->at(group);
    return g ? g->rows.size() : 0;
}
ObjectiveStatus ObjectiveRuntime::group_status(std::size_t group, std::size_t index) const {
    const auto* g = impl_->at(group);
    return g && index < g->rows.size() ? g->rows[index].status : ObjectiveStatus::disabled;
}
int ObjectiveRuntime::group_completed(std::size_t group, bool with_points, bool with_fractions) const {
    const auto* g = impl_->at(group);
    return g ? g->num_completed(with_points, with_fractions) : 0;
}
int ObjectiveRuntime::group_fraction(std::size_t group, std::size_t index) const {
    const auto* g = impl_->at(group);
    return g && index < g->rows.size() ? g->rows[index].fraction : 0;
}
void ObjectiveRuntime::set_group_status(std::size_t group, std::size_t index, ObjectiveStatus status) {
    auto* g = impl_->at(group);
    if (!g || index >= g->rows.size() || g->rows[index].status == status) return;
    if (status != ObjectiveStatus::complete) return g->set_status(index, status);
    g->newly.clear();
    g->finish(index);
    g->after_completion();
}
void ObjectiveRuntime::close_groups() {
    for (auto& group : impl_->groups) {
        group->evaluate = false;
        group->events.clear();
        for (auto& row : group->rows) row.status = ObjectiveStatus::disabled;
    }
}
void ObjectiveRuntime::make_group(std::size_t group, bool hints, bool guides) {
    if (auto* g = impl_->at(group)) g->make(hints, guides);
}
bool ObjectiveRuntime::guides_up(std::size_t objective) const {
    if (objective >= impl_->definition.objectives.size()) return false;
    return std::any_of(impl_->groups.begin(), impl_->groups.end(), [&](const auto& group) {
        return group->show_guides && std::any_of(group->rows.begin(), group->rows.end(), [&](const Row& row) {
            return row.objective == &impl_->definition.objectives[objective] && (row.status == ObjectiveStatus::active || row.status == ObjectiveStatus::enabled);
        });
    });
}
void ObjectiveRuntime::start_group(std::size_t group) {
    if (auto* g = impl_->at(group)) g->start();
}
void ObjectiveRuntime::reset_group(std::size_t group, bool cumulative) {
    if (auto* g = impl_->at(group)) g->reset(cumulative);
}
void ObjectiveRuntime::reset_objective(std::size_t group, std::size_t index, bool cumulative, bool status) {
    if (auto* g = impl_->at(group)) g->reset_one(index, cumulative, status);
}
void ObjectiveRuntime::set_group_evaluation(std::size_t group, bool on) {
    if (auto* g = impl_->at(group)) g->evaluate = on;
}
bool ObjectiveRuntime::group_evaluation(std::size_t group) const {
    const auto* g = impl_->at(group);
    return g && g->evaluate;
}
double ObjectiveRuntime::group_points(std::size_t group) const {
    const auto* g = impl_->at(group);
    return g ? g->points() : 0.0;
}
void ObjectiveRuntime::add_group_points(std::size_t group, double points) {
    if (auto* g = impl_->at(group)) g->rows.front().points += points;
}
void ObjectiveRuntime::set_group_point_requirement(std::size_t group, std::uint32_t points) {
    if (auto* g = impl_->at(group)) g->requirement = points;
}
bool ObjectiveRuntime::set_group_text(std::size_t group, std::size_t index, std::string text) {
    auto* g = impl_->at(group);
    if (!g || index >= g->rows.size() || text.empty()) return false;
    g->rows[index].text = std::move(text);
    return true;
}
std::vector<std::size_t> ObjectiveRuntime::shown_goals(std::size_t group, std::size_t most) const {
    std::vector<std::size_t> out;
    const auto* g = impl_->at(group);
    if (!g) return out;
    const auto in = [](std::uint32_t states, const Row& row) { return (states & static_cast<std::uint32_t>(row.status)) != 0; };
    const auto displayed = [](const Row& row) { return !row.objective || row.objective->display_in_hud.value_or(true); };
    const auto news = [&](const Row& row) { return row.news > 0 && in(g->mission.card_news, row); };
    const bool alone = !g->mission.card_live_beside_news && std::any_of(g->rows.begin(), g->rows.end(), [&](const Row& row) { return displayed(row) && news(row); });
    for (std::size_t i = 0; i < g->members.size() && out.size() < most; ++i) { // (the points objective, the last row, has no line)
        const auto& row = g->rows[i];
        if (alone && (row.status == ObjectiveStatus::enabled || row.status == ObjectiveStatus::active)) continue;
        if (displayed(row) && (in(g->mission.card_states, row) || news(row))) out.push_back(i);
    }
    return out;
}
unsigned ObjectiveRuntime::card_set_ups(std::size_t group) const {
    const auto* g = impl_->at(group);
    return g ? g->card_set_ups : 0;
}
std::string ObjectiveRuntime::group_text(std::size_t group, std::size_t index) const {
    const auto* g = impl_->at(group);
    if (!g || index >= g->rows.size()) return {};
    const auto& row = g->rows[index];
    return !row.text.empty() || !row.objective ? row.text : row.objective->label_hint;
}
std::string ObjectiveRuntime::failure_text(std::size_t group, std::size_t index, std::size_t failed_index) const {
    const auto* g = impl_->at(group);
    return g ? g->failure_text(index, failed_index) : std::string{};
}
std::size_t ObjectiveRuntime::add_unique_trick(std::size_t group) {
    auto* g = impl_->at(group);
    if (!g) return 0;
    if (!g->unique_trick.empty()) g->unique_tricks.push_back(std::exchange(g->unique_trick, {}));
    return g->unique_tricks.size();
}
std::vector<std::string> ObjectiveRuntime::unique_tricks(std::size_t group) const {
    const auto* g = impl_->at(group);
    return g ? g->unique_tricks : std::vector<std::string>{};
}
std::vector<RuntimeEvent> ObjectiveRuntime::take_group_events(std::size_t group) {
    auto* g = impl_->at(group);
    return g ? std::exchange(g->events, {}) : std::vector<RuntimeEvent>{};
}
std::vector<PredicateResult> ObjectiveRuntime::update(const Frame& frame) {
    for (float coordinate : frame.position)
        if (!std::isfinite(coordinate)) throw std::invalid_argument("Nonfinite mission position telemetry");
    if (!frame.in_sequence) return {};
    auto& im = *impl_;
    Tick tick{frame};
    // PROVISIONAL skater trigger body: 0.3 m radius, 0.5 m under to 1.5 m over the tracked body point, swept from the last tick
    // (a teleport-sized jump is not swept). The native overlap is the physics trigger's (TriggerEnterMsg 0x82C74290).
    Point from = im.position.value_or(frame.position);
    const float d[3]{from[0] - frame.position[0], from[1] - frame.position[1], from[2] - frame.position[2]};
    if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 4.f * 4.f) from = frame.position;
    for (const auto& v : im.definition.volumes)
        if (v.supported && v.overlaps(from, frame.position, 0.3f, 0.5f, 1.5f)) {
            tick.inside.insert(v.id);
            if (!im.inside.contains(v.id)) tick.entered.push_back(v.id);
        }
    const bool wiping = frame.wiping_out.value_or(false);
    tick.sequence_begin = *frame.in_sequence && !im.in_sequence;
    tick.sequence_end = frame.sequence_completed.value_or(false) || (!*frame.in_sequence && im.in_sequence);
    tick.bail_begin = wiping && !im.wiping_out;
    tick.bailing = frame.bailing;
    tick.bail_over = im.bailing && !tick.bailing;
    im.position = frame.position;
    im.inside = tick.inside;
    im.in_sequence = *frame.in_sequence && !frame.sequence_completed.value_or(false); // (a line that ends as the next one runs on: two lines)
    im.wiping_out = wiping;
    im.bailing = tick.bailing;
    std::vector<PredicateResult> results;
    for (auto& group : im.groups) {
        group->update(tick);
        for (auto& result : group->results) results.push_back(std::move(result));
    }
    return results;
}
} // namespace skate3::missions
