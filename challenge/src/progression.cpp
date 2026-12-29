// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/challenge/progression.hpp"
#include "lua_values.hpp"
extern "C" {
#include "lua.h"
}
#include <algorithm>
#include <cstdio>

namespace skate3::challenge {
namespace {
using Ref = assets::ChallengeDb::Ref;
constexpr std::uint64_t kActionTriggers = 0x40417FF1EFEFD7DBull;   // Observatory::tObservatoryTrigger[] {u32 kind, u32, u64 target, u64 value}
constexpr std::uint64_t kActionFlag = 0xEC7A860A5187B15Dull;       // bool: a fired action is also kept in the second list
constexpr std::uint64_t kGroupMembers = 0xEC1C213BBDBF1A68ull;     // progression_group: its member challenges
// progression_state `Events`: tChallengePresentationEvent[] (Events.*), looked up by name (TU3 element key 0x090B6C85).

std::uint32_t be32(std::span<const std::uint8_t> s, std::size_t at) {
    return at + 4 <= s.size() ? std::uint32_t(s[at]) << 24 | std::uint32_t(s[at + 1]) << 16 | std::uint32_t(s[at + 2]) << 8 | s[at + 3] : 0;
}
std::uint64_t be64(std::span<const std::uint8_t> s, std::size_t at) { return std::uint64_t(be32(s, at)) << 32 | be32(s, at + 4); }
// The collection key of a reference element: a RefSpec (24 bytes: class, key, extra) or a ClassRefSpec (16 bytes: key first).
std::uint64_t element_key(std::span<const std::uint8_t> item) { return item.size() >= 24 ? be64(item, 8) : be64(item, 0); }
} // namespace

Progression::Progression(const assets::ChallengeDb& db, Host* host) : db_(db), runtime_(db), host_(host) {
    runtime_.persistent_globalvars = true;
    runtime_.log = [this](std::string_view text) { say(text); };
    bind();
}

Progression::~Progression() = default;

void Progression::say(std::string_view text) const {
    if (log) log(text);
}

std::string Progression::name_of(std::uint64_t key) const {
    if (const auto it = names_.find(key); it != names_.end()) return it->second;
    char text[24];
    std::snprintf(text, sizeof text, "0x%016llX", static_cast<unsigned long long>(key));
    return text;
}

std::uint64_t Progression::key_of(std::string_view name) {
    const auto key = assets::attrib_hash64(name);
    names_.emplace(key, std::string(name));
    return key;
}

Ref Progression::record(std::string_view class_name, std::uint64_t key) const {
    const auto class_key = assets::attrib_hash64(class_name);
    if (auto ref = db_.find("data/db/progressionbanks/main", class_key, key)) return ref;
    for (const auto& info : db_.vaults()) // each DLC pack's own progression bank
        if (!info.package.empty() && info.path.find("/progressionbanks/") != std::string::npos)
            if (auto ref = db_.find(info.path, class_key, key)) return ref;
    return {};
}

int Progression::status(std::uint64_t challenge_key) const {
    const auto it = challenge_status.find(challenge_key);
    return it == challenge_status.end() ? kNotCompleted : it->second;
}

void Progression::set_status(std::uint64_t challenge_key, int level) {
    challenge_status[challenge_key] = level;
    challenge_changed(challenge_key);
}

std::array<std::int32_t, 5> Progression::milestone_progress() {
    constexpr auto bank = "data/db/progressionbanks/main";
    if (const auto* vault = milestones_.empty() ? db_.vault(bank) : nullptr) {
        for (const auto& action : vault->collections()) {
            if (action.class_key != assets::attrib_hash64("progression_action") || action.parent != assets::attrib_hash64("milestone_actions")) continue;
            if (const auto* triggers = db_.field(Ref{vault, &action, bank}, kActionTriggers); triggers && triggers->array && !triggers->array->items.empty())
                milestones_.emplace_back(static_cast<std::int32_t>(be64(triggers->array->items[0], 16)), action.key);
        }
        std::sort(milestones_.begin(), milestones_.end());
    }
    const auto count = static_cast<int>(milestones_.size());
    int at = count - static_cast<int>(tracker.milestones); // 827CD728: the ones that came, but for those whose page is still to be shown
    for (const auto& milestone : milestones_) at -= std::find(active_actions.begin(), active_actions.end(), milestone.second) != active_actions.end();
    const bool counts = status(assets::attrib_hash64("photo_univ_05")) != kNotCompleted;
    if (!counts) at = 0;
    const auto takes = [&](int i) { return i >= 0 && i < count ? milestones_[static_cast<std::size_t>(i)].first : 0; };
    return {status(assets::attrib_hash64("film_skpk_univ_01")) == kNotCompleted ? -2 : counts ? at : -1, count, takes(at - 1), takes(at),
            static_cast<std::int32_t>(rewards[0] + rewards[1] + rewards[2] + rewards[3])};
}

// ------------------------------------------------------------------------------------------------------- evaluator
void Progression::start(const Ref& graph) { // sub_82C1B048
    auto* instance = runtime_.add_graph(graph, graph.collection->key); // id and template key are both the graph's key
    if (!instance) return;
    running_ = instance;
    running_name_ = instance->name;
    finished_ = false;
    instance->on_complete = [this](Graph& done) { // "cStateGraphCompleteCallback" sub_82C1AA20: reset; destroyed at the next update
        runtime_.reset(done);
        finished_ = true;
    };
    if (runtime_.trace) say("PROGRESSION_GRAPH start " + running_name_);
    runtime_.start(*instance);
}

void Progression::run_graph(const Ref& graph) { // sub_82C1AF88
    if (!graph) return;
    if (running_ || !pending_.empty()) pending_.push_back(graph);
    else start(graph);
}

void Progression::update() {
    // Events.ExecuteEventsAndChangeState: the state changes when the presentation group is released.
    for (auto it = events_running_.begin(); it != events_running_.end();) {
        if (!host().finished("events:" + std::to_string(it->id))) {
            ++it;
            continue;
        }
        if (it->graph == running_ && !finished_) runtime_.impl_request_state(*it->graph, it->state);
        it = events_running_.erase(it);
    }
    for (auto it = photo_requests_.begin(); it != photo_requests_.end();) {
        if (!host().finished("teambrand:" + std::to_string(*it))) {
            ++it;
            continue;
        }
        runtime_.post(Message{hash32("cMsgChallengeTeamBrandImageComplete"),
                              {{"ArenaID", 0.f}, {"TextureID", 0.f}, {"Filename", 0.f}, {"RequestID", static_cast<float>(*it)}}});
        it = photo_requests_.erase(it);
    }
    while (yes_no_open_ > 0 && host().finished("yesno")) {
        --yes_no_open_;
        // The game's answer; without one the popup's default selection (No).
        const auto answer = host().query(Request{"Popup.YesNoAnswer", {}, {}, nullptr});
        const bool yes = answer && std::holds_alternative<bool>(*answer) && std::get<bool>(*answer);
        runtime_.post(Message{hash32(yes ? "cMsgHUDYes" : "cMsgHUDNo"), {}});
    }
    while (popups_open_ > 0 && host().finished("skate101")) {
        --popups_open_;
        runtime_.post(Message{hash32("cMsgHUDComplete"), {}});
    }
    if (running_ && finished_) { // sub_82C1B1A8
        if (runtime_.trace) say("PROGRESSION_GRAPH complete " + running_name_);
        std::erase_if(events_running_, [&](const PendingEvents& e) { return e.graph == running_; });
        runtime_.remove_graph(running_);
        running_ = nullptr;
        running_name_.clear();
        finished_ = false;
    }
    if (!running_ && !pending_.empty()) {
        const auto next = pending_.front();
        pending_.pop_front();
        start(next);
    }
    runtime_.update();
}

// ----------------------------------------------------------------------------------------------------------- actions
bool Progression::evaluate(std::uint64_t action_key) { // sub_82C1CA48
    const auto action = record("progression_action", action_key);
    if (!action) return false;
    if (const auto* triggers = db_.field(action, kActionTriggers); triggers && triggers->array) {
        for (const auto& raw : triggers->array->items) { // all must hold; the loop breaks on the first that does not
            const auto kind = be32(raw, 0);
            const auto target = be64(raw, 8), value = be64(raw, 16);
            bool holds = true;
            switch (kind) {
            case 0: holds = rewards[0] + rewards[1] + rewards[2] + rewards[3] >= value; break;
            case 1: { // at least `value` challenges of the group are completed
                std::uint64_t done = 0;
                if (const auto group = record("progression_group", target))
                    if (const auto* members = db_.field(group, kGroupMembers); members && members->array)
                        for (const auto& member : members->array->items) done += status(element_key(member)) != kNotCompleted;
                holds = done >= value;
                break;
            }
            case 2: holds = status(target) != kNotCompleted; break;
            case 3: holds = false; break; // fired by script only
            case 4: holds = rewards[5] >= value; break;
            case 5: holds = rewards[4] >= value; break;
            default: break;               // other kinds are ignored
            }
            if (!holds) return false;
        }
    }
    // Fired.
    if (const auto* flag = db_.field(action, kActionFlag); flag && !flag->array && !flag->raw.empty() && flag->raw[0] != 0) flagged_actions.push_back(action_key);
    fired_log.push_back(name_of(action_key));
    if (runtime_.trace) say("PROGRESSION_ACTION fired " + name_of(action_key));
    if (const auto* graph = db_.field(action, assets::attrib_hash64("StateGraph")); graph && !graph->array) {
        const auto key = element_key(graph->raw);
        if (key) run_graph(record("progression_stategraph", key));
    }
    return true;
}

bool Progression::activate_action(std::string_view name) { // sub_82C1BF50
    const auto key = key_of(name);
    if (!record("progression_action", key)) return false;
    if (std::find(active_actions.begin(), active_actions.end(), key) != active_actions.end()) return true;
    if (!evaluate(key)) active_actions.insert(active_actions.begin(), key); // the list's head (0x825C4858): the newest is evaluated first
    return true;
}

void Progression::deactivate_action(std::string_view name) {
    const auto key = key_of(name);
    std::erase(active_actions, key);
}

void Progression::evaluate_actions() { // sub_82C1C178
    const auto snapshot = active_actions;
    for (const auto key : snapshot)
        if (std::find(active_actions.begin(), active_actions.end(), key) != active_actions.end() && evaluate(key)) std::erase(active_actions, key);
}

void Progression::evaluate_where(const std::function<bool(std::uint32_t, std::uint64_t)>& watches) {
    const auto snapshot = active_actions;
    for (const auto key : snapshot) {
        const auto action = record("progression_action", key);
        const auto* triggers = action ? db_.field(action, kActionTriggers) : nullptr;
        if (!triggers || !triggers->array) continue;
        const auto& items = triggers->array->items;
        if (std::any_of(items.begin(), items.end(), [&](const auto& raw) { return watches(be32(raw, 0), be64(raw, 8)); }) &&
            std::find(active_actions.begin(), active_actions.end(), key) != active_actions.end() && evaluate(key))
            std::erase(active_actions, key);
    }
}

void Progression::challenge_changed(std::uint64_t challenge_key) { // sub_82C1C698
    evaluate_where([&](std::uint32_t kind, std::uint64_t target) {
        if (kind == 2) return target == challenge_key;
        if (kind != 1) return false;
        const auto group = record("progression_group", target);
        const auto* members = group ? db_.field(group, kGroupMembers) : nullptr;
        return members && members->array &&
               std::any_of(members->array->items.begin(), members->array->items.end(), [&](const auto& member) { return element_key(member) == challenge_key; });
    });
}

void Progression::evaluate_counters(std::initializer_list<std::uint32_t> kinds) { // sub_82C1C498 / sub_82C1C2A0
    evaluate_where([&](std::uint32_t kind, std::uint64_t) { return std::find(kinds.begin(), kinds.end(), kind) != kinds.end(); });
}

bool Progression::activate_challenge(std::uint64_t key) { // 0x82C1D7D0
    if (!key || status(key) != kNotCompleted || !active_challenges.insert(key).second) return false;
    new_challenges.insert(key);
    return true;
}

// ------------------------------------------------------------------------------------------------------- shared variables
namespace {
constexpr const char* kSharedVars = "SharedVarsTable_0xce5b5265bcf0388c"; // the registry field Runtime::deliver passes as `globalvars`
}
std::vector<std::pair<std::string, bool>> Progression::shared_vars() {
    std::vector<std::pair<std::string, bool>> out;
    auto* L = runtime_.lua();
    const int top = lua_gettop(L);
    lua_getfield(L, LUA_REGISTRYINDEX, kSharedVars);
    if (lua_istable(L, -1))
        for (lua_pushnil(L); lua_next(L, -2) != 0; lua_pop(L, 1))
            if (lua_type(L, -2) == LUA_TSTRING && lua_isboolean(L, -1)) out.emplace_back(lua_tostring(L, -2), lua_toboolean(L, -1) != 0);
    lua_settop(L, top);
    std::sort(out.begin(), out.end());
    return out;
}

void Progression::set_shared_var(std::string_view name, bool value) {
    auto* L = runtime_.lua();
    const int top = lua_gettop(L);
    lua_getfield(L, LUA_REGISTRYINDEX, kSharedVars);
    if (!lua_istable(L, -1)) {
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, kSharedVars);
    }
    lua_pushboolean(L, value);
    lua_setfield(L, -2, std::string(name).c_str());
    lua_settop(L, top);
}

// ----------------------------------------------------------------------------------------------------------- natives
Request Progression::make_request(std::string_view name, Call& call) const {
    Request request;
    request.name = std::string(name);
    auto* L = call.lua();
    for (int i = 1; i <= call.count(); ++i) {
        switch (lua_type(L, i)) {
        case LUA_TBOOLEAN: request.args.emplace_back(lua_toboolean(L, i) != 0); break;
        case LUA_TNUMBER: request.args.emplace_back(static_cast<float>(lua_tonumber(L, i))); break;
        case LUA_TSTRING: request.args.emplace_back(call.string(i)); break;
        case LUA_TLIGHTUSERDATA: request.args.emplace_back(LightPointer{lua_touserdata(L, i)}); break;
        case LUA_TUSERDATA:
            if (const auto id = LuaValues::to_u64(L, i)) request.args.emplace_back(U64{*id});
            else request.args.emplace_back(std::monostate{});
            break;
        default: request.args.emplace_back(std::monostate{});
        }
    }
    return request;
}

void Progression::forward(std::string_view module, std::string_view name) {
    const auto full = std::string(module) + "." + std::string(name);
    runtime_.bind(module, name, [this, full](Call& call) {
        host().request(make_request(full, call));
        return 0;
    });
}

void Progression::bind() {
    // Actions (0x827D05E8 / 0x827D0678).
    runtime_.bind("Actions", "ActivateAction", [this](Call& call) {
        const auto name = call.string(1);
        if (!activate_action(name)) say("PROGRESSION no action named " + name);
        return 0;
    });
    runtime_.bind("Actions", "DeactivateAction", [this](Call& call) {
        deactivate_action(call.string(1));
        return 0;
    });
    // ChallengeStatus (table 0x82311600): names are hashed with Attrib::hash64.
    runtime_.bind("ChallengeStatus", "ActivateChallenge", [this](Call& call) {
        const auto name = call.string(1);
        const auto key = key_of(name);
        if (activate_challenge(key)) host().request(make_request("ChallengeStatus.ActivateChallenge", call));
        return 0;
    });
    runtime_.bind("ChallengeStatus", "DeactivateChallenge", [this](Call& call) { // the same function as Actions.DeactivateAction in TU3's table
        const auto name = call.string(1);
        const auto key = key_of(name);
        std::erase(active_actions, key);
        if (active_challenges.erase(key)) host().request(make_request("ChallengeStatus.DeactivateChallenge", call));
        return 0;
    });
    runtime_.bind("ChallengeStatus", "ActivateChallengeGroup", [this](Call& call) {
        const auto group = record("progression_group", key_of(call.string(1)));
        if (const auto* members = group ? db_.field(group, kGroupMembers) : nullptr; members && members->array)
            for (const auto& member : members->array->items) {
                const auto key = element_key(member);
                if (activate_challenge(key)) {
                    Request request;
                    request.name = "ChallengeStatus.ActivateChallenge";
                    request.args = {U64{key}};
                    host().request(request);
                }
            }
        return 0;
    });
    runtime_.bind("ChallengeStatus", "DeactivateChallengeGroup", [this](Call& call) {
        const auto group = record("progression_group", key_of(call.string(1)));
        if (const auto* members = group ? db_.field(group, kGroupMembers) : nullptr; members && members->array)
            for (const auto& member : members->array->items) active_challenges.erase(element_key(member));
        return 0;
    });
    runtime_.bind("ChallengeStatus", "IsChallengeActive", [this](Call& call) { return call.push(active_challenges.contains(key_of(call.string(1)))); });
    runtime_.bind("ChallengeStatus", "IsChallengePassed", [this](Call& call) { return call.push(status(key_of(call.string(1))) != kNotCompleted); });
    runtime_.bind("ChallengeStatus", "GetChallengeCompletionLevel", [this](Call& call) { return call.push(status(key_of(call.string(1)))); });
    runtime_.bind("ChallengeStatus", "GetNumCompletedChallenges", [this](Call& call) {
        int count = 0;
        for (const auto& [key, level] : challenge_status) count += level != kNotCompleted;
        return call.push(count);
    });
    // Events (table 0x82311720): they work on the CURRENT state of the calling graph, whose record carries a list of
    // tChallengePresentationEvent (field 090B6C859C374581).
    const auto state_events = [this](Request& request) {
        auto* graph = runtime_.current_graph();
        const auto* state = graph && graph->tmpl ? graph->tmpl->find(graph->current) : nullptr;
        if (!state) return false;
        const auto ref = record("progression_state", state->key);
        const auto* events = ref ? db_.field(ref, assets::attrib_hash64("Events")) : nullptr;
        if (!events || !events->array || events->array->items.empty()) return false;
        request.args.emplace_back(graph->name + "/" + state->name);
        for (const auto& item : events->array->items) { // {type, arg1, arg2, mask}: the args are offsets of strings in the vault
            request.args.emplace_back(static_cast<float>(be32(item, 0)));
            for (std::size_t word : {std::size_t{4}, std::size_t{8}}) {
                const auto pointer = be32(item, word);
                request.args.emplace_back(pointer > 16 && pointer < events->heap.size() ? events->heap_string(pointer) : std::string());
            }
        }
        return true;
    };
    // ExecuteEventsAndChangeState(state [, bool]) 0x827D16F0: the group starts now and the state changes when it is released;
    // a state without events changes at once.
    runtime_.bind("Events", "ExecuteEventsAndChangeState", [this, state_events](Call& call) {
        auto* graph = runtime_.current_graph();
        if (!graph) return 0;
        Request request;
        request.name = "Events.ExecuteEvents";
        if (!state_events(request)) {
            runtime_.impl_request_state(*graph, call.string(1));
            return 0;
        }
        const int id = ++next_events_;
        request.args.insert(request.args.begin(), static_cast<float>(id));
        host().request(request);
        events_running_.push_back({graph, call.string(1), id});
        return 0;
    });
    runtime_.bind("Events", "ExecuteEvents", [this, state_events](Call&) {
        Request request;
        request.name = "Events.ExecuteEvents";
        if (state_events(request)) {
            request.args.insert(request.args.begin(), static_cast<float>(++next_events_));
            host().request(request);
        }
        return 0;
    });
    // DeferEventsAndChangeState(state) 0x827D1970: the group is appended to the deferred list (started later by the game) and
    // the state changes right away.
    runtime_.bind("Events", "DeferEventsAndChangeState", [this, state_events](Call& call) {
        auto* graph = runtime_.current_graph();
        if (!graph) return 0;
        Request request;
        request.name = "Events.DeferEvents";
        if (state_events(request)) host().request(request);
        runtime_.impl_request_state(*graph, call.string(1));
        return 0;
    });
    runtime_.bind("Events", "DeferEvents", [this, state_events](Call&) {
        Request request;
        request.name = "Events.DeferEvents";
        if (state_events(request)) host().request(request);
        return 0;
    });
    // What a reward, a teammate, a brand tier, an achievement ... IS in the game: the host's (the save and the screens).
    bind_rewards(); // Unlock.*, TeamBrand.UnlockTier (progression_rewards.cpp)
    // TeamBrand.LoadChallengeCareerPhoto(challengeName) 0x827D0288 -> request id: the render side loads the saved career photo
    // of that challenge; when it is there cMsgChallengeTeamBrandImageComplete {ArenaID, TextureID, Filename, RequestID}
    // (0xA2600B39) reaches the graphs (photo_anyw_11_stategraph's billboard celebration waits for it).
    runtime_.bind("TeamBrand", "LoadChallengeCareerPhoto", [this](Call& call) {
        const int id = ++next_photo_request_;
        auto request = make_request("TeamBrand.LoadChallengeCareerPhoto", call);
        request.args.emplace_back(static_cast<float>(id));
        host().request(request);
        photo_requests_.push_back(id);
        return call.push(id);
    });
    forward("TeamBrand", "UnloadChallengeCareerPhoto");
    for (const char* name : {"HideScreen", "UnhideScreen"}) forward("Progression", name);
    forward("Achievement", "GrantAchievement");
    forward("Discovery", "AllowDiscovery");
    forward("Discovery", "SetDiscoveryStatus"); // (name, status): the challenge system's discovery map (Managers::discovery in the game)
    // Notifications101.Show101(title, description) 0x827D0040: the Skate 101 popup (FE state 30). Closing it posts
    // cMsgHUDComplete (0x3AFB7BB6: the graphs that show one wait for `hudcomplete`).
    runtime_.bind("Notifications101", "Show101", [this](Call& call) {
        host().request(make_request("Notifications101.Show101", call));
        ++popups_open_;
        return 0;
    });
    // Popup.ShowYesNoPopup(title, description) 0x828556D8: two options (No = 0, the default selection; Yes = 1); the answer is
    // sent as cMsgHUDNo (0x4EDC56C2) / cMsgHUDYes (0xE4A8382F) by the popup's callback 0x825DE720. The graphs that show one
    // wait for it (tut_sksc_basic: leave Skate School?).
    runtime_.bind("Popup", "ShowYesNoPopup", [this](Call& call) {
        host().request(make_request("Popup.ShowYesNoPopup", call));
        ++yes_no_open_;
        return 0;
    });
    forward("SignUp", "SetAutoSignUp");
    forward("SkateFeed", "SendMessage");
    // Teleport.TeleportLocalToWorld(location, world, on board) 82D5C948: the location is a name or a challenge's tLocationID.
    runtime_.bind("Teleport", "TeleportLocalToWorld", [this](Call& call) {
        auto request = make_request("Teleport.TeleportLocalToWorld", call);
        if (const auto* location = call.pointer(1)) request.args[0] = runtime_.location_name(location);
        host().request(request);
        return 0;
    });
}

} // namespace skate3::challenge
