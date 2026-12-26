// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/challenge/managers.hpp"
#include "skate3/challenge/graph_data.hpp"
#include "lua_values.hpp"
extern "C" {
#include "lua.h"
}
#include <algorithm>
#include <bit>
#include <cmath>

namespace skate3::challenge {
namespace {
using Ref = assets::ChallengeDb::Ref;
enum HandleKind { kHud = 1, kPresentation, kReel, kIndicators };

std::uint32_t be32(std::span<const std::uint8_t> s, std::size_t at) {
    return at + 4 <= s.size() ? std::uint32_t(s[at]) << 24 | std::uint32_t(s[at + 1]) << 16 | std::uint32_t(s[at + 2]) << 8 | s[at + 3] : 0;
}
// An attribute of the activity, found as `self.Name` finds it (challenges record, global data, local data: the first whose
// class defines the field). `owner` receives the collection that holds the value.
const assets::AttribValue* attribute(const Runtime& runtime, const Activity& activity, std::uint64_t key, Ref* owner = nullptr) {
    for (const auto* container : {&activity.records.definition, &activity.records.global_data, &activity.records.local_data}) {
        if (!*container) continue;
        const auto* cls = container->db->find_class(container->collection->class_key);
        if (!cls || !cls->field(key)) continue;
        return runtime.db().field(*container, key, owner);
    }
    return nullptr;
}
const assets::AttribValue* attribute(const Runtime& runtime, const Activity& activity, std::string_view name, Ref* owner = nullptr) {
    return attribute(runtime, activity, assets::attrib_hash64(name), owner);
}
// The first field of the record's class with that attrib type (for fields whose name string is not known).
const assets::AttribValue* field_of_type(const Runtime& runtime, const Ref& record, std::string_view type_name) {
    if (!record) return nullptr;
    const auto* cls = record.db->find_class(record.collection->class_key);
    if (!cls) return nullptr;
    const auto type = assets::attrib_hash64(type_name);
    for (const auto& field : cls->fields)
        if (field.type == type) return runtime.db().field(record, field.key);
    return nullptr;
}
// HUDManager2's group name hash: h = 0xFFFFFFFF; h = h * 33 + c. HUD2.GetGroupHash and cMsgHUDLoaded.GroupHash both carry
// float((int32)h), so they compare equal in the scripts.
float hud_group_hash(std::string_view name) {
    std::uint32_t h = 0xFFFFFFFFu;
    for (const unsigned char c : name) h = h * 33u + c;
    return static_cast<float>(static_cast<std::int32_t>(h));
}
} // namespace

Managers::Managers(Runtime& runtime, Host* host) : runtime_(runtime), host_(host) {
    bind_objectives();
    bind_hud();
    bind_presentation();
    bind_actors();
    bind_misc();
    bind_modes();
}

Managers::~Managers() = default;

Managers::Handle* Managers::make_handle(int kind, Activity* activity) {
    auto& handle = handles_.emplace_back(std::make_unique<Handle>());
    handle->kind = kind;
    handle->id = ++next_id_;
    handle->activity = activity;
    return handle.get();
}

Managers::Handle* Managers::handle(const void* pointer, int kind) const {
    for (const auto& h : handles_)
        if (h.get() == pointer && h->kind == kind) return h.get();
    return nullptr;
}

Request Managers::make_request(std::string_view name, Call& call) const {
    Request request;
    request.name = std::string(name);
    request.activity = runtime_.current();
    auto* L = call.lua();
    for (int i = 1; i <= call.count(); ++i) {
        if (auto* activity = LuaValues::to_activity(L, i)) { // `self`
            request.activity = activity;
            continue;
        }
        switch (lua_type(L, i)) {
        case LUA_TBOOLEAN: request.args.emplace_back(lua_toboolean(L, i) != 0); break;
        case LUA_TNUMBER: request.args.emplace_back(static_cast<float>(lua_tonumber(L, i))); break;
        case LUA_TSTRING: request.args.emplace_back(call.string(i)); break;
        case LUA_TLIGHTUSERDATA: request.args.emplace_back(LightPointer{lua_touserdata(L, i)}); break;
        case LUA_TUSERDATA:
            if (const auto id = LuaValues::to_u64(L, i)) request.args.emplace_back(U64{*id});
            else if (const auto ref = LuaValues::to_ref(L, i)) request.args.emplace_back(U64{ref.collection->key});
            else request.args.emplace_back(std::monostate{});
            break;
        case LUA_TTABLE: {
            const auto count = static_cast<int>(lua_objlen(L, i));
            for (int k = 1; k <= count; ++k) {
                lua_rawgeti(L, i, k);
                request.list.push_back(static_cast<float>(lua_tonumber(L, -1)));
                lua_pop(L, 1);
            }
            break;
        }
        default: request.args.emplace_back(std::monostate{});
        }
    }
    return request;
}

Request Managers::place_request(std::string_view name, Call& call) const {
    auto request = make_request(name, call);
    if (request.args.size() < 2) return request;
    const auto* pointer = std::get_if<LightPointer>(&request.args[1]); // a tLocationID
    if (!pointer) return request;
    request.args[1] = runtime_.location_name(pointer->pointer);
    return request;
}

void Managers::forward(std::string_view module, std::string_view name) {
    const auto full = std::string(module) + "." + std::string(name);
    runtime_.bind(module, name, [this, full](Call& call) {
        host().request(make_request(full, call));
        return 0;
    });
}

void Managers::update() {
    // HUDManager2::Update: cMsgHUDLoaded {GroupHash} (0x03561D20, queued) once every component of a group has loaded. A group
    // without components never announces itself (offline).
    for (auto& group : hud_groups_) {
        if (group.announced || group.components.empty() || !host().finished("hud:" + group.name)) continue;
        group.announced = true;
        runtime_.post(Message{hash32("cMsgHUDLoaded"), {{"GroupHash", hud_group_hash(group.name)}}});
    }
    // cChallengePresentationDirector (sub_82DBADE8): cMsgPresentationEventGroupFinished {ChallengePresentationGroup}, queued,
    // after the group's last event.
    for (auto it = running_presentations_.begin(); it != running_presentations_.end();) {
        if (!host().finished("presentation:" + std::to_string((*it)->id))) {
            ++it;
            continue;
        }
        runtime_.post(Message{hash32("cMsgPresentationEventGroupFinished"), {{"ChallengePresentationGroup", LightPointer{*it}}}});
        (*it)->started = false;
        it = running_presentations_.erase(it);
    }
    // cHighlightReelManager: cMsgHighlightReelComplete is SENT (immediate) when the last highlight finished.
    for (auto it = running_reels_.begin(); it != running_reels_.end();) {
        if (!host().finished("reel:" + std::to_string((*it)->id))) {
            ++it;
            continue;
        }
        (*it)->started = false;
        it = running_reels_.erase(it);
        // A highlight is an NIS (a replay of the stored frames): NISManager (sub_8285F720) sends cMsgNISChallengeNotify {1} and
        // queues cMsgNISComplete when it ends; cHighlightGroup::OnNisCompleteMsg 0x82BCDFC0 completes the reel after the last
        // one. The photo graph's display_photo state waits for the notify (photo selection), the others for the reel.
        runtime_.send(Message{hash32("cMsgNISChallengeNotify"), {{"NotificationID", 1.f}}});
        runtime_.post(Message{hash32("cMsgNISComplete"), {{"NISSkipped", false}}});
        runtime_.send(Message{hash32("cMsgHighlightReelComplete"), {}});
    }
    // NISManager (sub_8285F720): at the end of a cutscene cMsgNISChallengeNotify {1} is sent, then cMsgNISComplete {NISSkipped}
    // is queued.
    if (nis_running_ && host().finished("nis")) {
        nis_running_ = false;
        runtime_.send(Message{hash32("cMsgNISChallengeNotify"), {{"NotificationID", 1.f}}});
        const auto skipped = host().query(Request{"NIS.Skipped", {}, {}, nullptr});
        runtime_.post(Message{hash32("cMsgNISComplete"), {{"NISSkipped", skipped && std::holds_alternative<bool>(*skipped) && std::get<bool>(*skipped)}}});
    }
    update_screen();
    // AI.SpawnAIAtLocation: cMsgSkaterCreated {PlayerID} once the skater exists in the world (INFERRED sender: the simulation).
    while (!spawns_pending_.empty() && host().finished("spawn:" + std::to_string(spawns_pending_.front()))) {
        const int player = spawns_pending_.front();
        spawns_pending_.erase(spawns_pending_.begin());
        runtime_.post(Message{hash32("cMsgSkaterCreated"), {{"PlayerID", static_cast<float>(player)}}});
    }
    update_race();
}

// ----------------------------------------------------------------------------------------- the race
float Managers::race_time(const Racer& racer) const {
    if (racer.finished) return racer.finish_time;
    const auto timer = runtime_.timers().find(racer.timer);
    return timer == runtime_.timers().end() ? 0.f : static_cast<float>(timer->second.frames) * 0.016666668f;
}

// The metres to the end of the race (82560790) for somebody at `at` who has gone through `gate` splits of `leg`.
static float race_metres_left(const std::vector<std::vector<missions::Point>>& legs, const missions::Point& at, std::size_t leg, std::size_t gate) {
    const auto distance = [](const missions::Point& a, const missions::Point& b) { return std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]); };
    const auto length = [&](const std::vector<missions::Point>& points, std::size_t from) {
        float sum = 0.f;
        for (std::size_t k = from; k + 1 < points.size(); ++k) sum += distance(points[k], points[k + 1]);
        return sum;
    };
    const auto& points = legs[leg];
    const auto ahead = [&](std::size_t next) { // (82560A88) how far point `next` is in front of the racer, along the way from the one before it
        if (next >= points.size()) return 0.f;
        const auto &a = points[next - 1], &b = points[next];
        const float way = distance(a, b);
        return way > 0.f ? ((b[0] - at[0]) * (b[0] - a[0]) + (b[1] - at[1]) * (b[1] - a[1]) + (b[2] - at[2]) * (b[2] - a[2])) / way : 0.f;
    };
    std::size_t next = gate + 1;
    float first = ahead(next);
    while (first < 0.f) first = ahead(++next); // past it, though not through it
    float sum = std::abs(first) + length(points, next);
    for (std::size_t later = leg + 1; later < legs.size(); ++later) sum += length(legs[later], 0);
    return sum;
}

// cChallengeRaceManager's tick (RECOVERED, TU3 82560170): every racer's time to the finish at 9 m/s, from it the order and the gaps.
void Managers::update_race() {
    if (!race_active_ || racers_.empty()) return;
    std::vector<Racer*> order;
    for (auto& [id, racer] : racers_) {
        order.push_back(&racer);
        if (racer.disconnected) continue;
        racer.estimated = 0.f;
        const auto leg = static_cast<std::size_t>((std::max)(0, racer.leg)), gate = static_cast<std::size_t>((std::max)(0, racer.gate));
        if (racer.finished || leg >= race_legs_.size()) continue;
        auto at = racer_position ? racer_position(id) : std::nullopt;
        if (!at) at = race_legs_[leg][(std::min)(gate, race_legs_[leg].size() - 1)];
        racer.estimated = race_metres_left(race_legs_, *at, leg, gate) * 0.11111111f;
    }
    std::stable_sort(order.begin(), order.end(), [](const Racer* a, const Racer* b) { // 8255FB38
        if (a->disconnected != b->disconnected) return b->disconnected;
        if (a->finished != b->finished) return a->finished;
        return a->finished ? a->rank < b->rank : a->estimated < b->estimated;
    });
    const auto& first = *order.front();
    int rank = 0;
    for (auto* racer : order) {
        racer->rank = ++rank;
        racer->gap = racer->estimated - first.estimated + (first.finished ? race_time(*racer) - first.finish_time : 0.f);
    }
}

// ----------------------------------------------------------------------------------------- the screen and the skaters' moves
void Managers::effect_finished(int effect) {
    runtime_.post(Message{hash32("cMsgEffectFinished"), {{"Effect", static_cast<float>(effect)}}});
    transition_.ended.push_back(effect);
}

// From a fade's start to its end no HUD is drawn (HUDManager2 +24, bit 8) and the pause menu is off. That byte is the one of the graphs' own
// Pause natives, so the end of a fade also undoes a graph's DisablePauseMenuAndBackpack: the 1-Up counts on it.
void Managers::hide_hud(bool on) {
    hud_hidden_ = on;
    host().request({on ? "Pause.DisablePauseMenuAndBackpack" : "Pause.EnablePauseMenuAndBackpack", {}, {}, nullptr});
}

// StartEffect 82D5BEB0
void Managers::start_effect(Effect effect, float seconds) {
    if (effect != OOB) hide_hud(true);
    if (effects_[FadeOut].held) { // the screen is already black
        if (effect == FadeOut) effect_finished(FadeOut);
        else if (effect != OOB) effects_[FadeOut] = {};
    }
    auto& slot = effects_[effect];
    slot.active = true;
    slot.left = slot.total = seconds;
}

void Managers::reset_effect(Effect effect) { // 82D5BFB0
    if (effect != OOB) hide_hud(false);
    if (effects_[effect].active) effects_[effect].resetting = true;
}

void Managers::reset_screen() {
    effects_ = {};
    hud_hidden_ = false;
    transition_ = {};
    teleports_pending_.clear();
}

int Managers::activity_int(const Activity* activity, std::string_view field, int fallback) const {
    if (activity)
        for (const auto* records : {&activity->records.local_data, &activity->records.global_data, &activity->records.definition})
            if (*records)
                if (const auto* value = runtime_.db().field(*records, assets::attrib_hash64(field)); value && !value->array && value->raw.size() >= 4)
                    return static_cast<int>(be32(value->raw, 0));
    return fallback;
}

// (the 4th value: the activity's HostCharacter, which the audio side reads for the camera man's lines: Reda 30 or
// the Skate Coach 31 hosting makes him speak them; 104 = none)
void Managers::mission_speech(Activity* activity, int character, int id, int param) {
    if (character == 104 || id == 0) return;
    Request request;
    request.name = "ChallengeSpeech.PlayMissionSpeech";
    request.activity = activity;
    request.args = {static_cast<float>(character), static_cast<float>(id), static_cast<float>(param), static_cast<float>(activity_int(activity, "HostCharacter", 104))};
    host().request(request);
}

void Managers::speak(Activity& activity, std::string_view speaker, int line) {
    int character = enum_number("eSk8Characters", speaker).value_or(-1); // (a misspelt name: the lines from 5000 on need no speaker)
    if (character == 39) // Unknown
        if (const int other = activity_int(&activity, "AudioCharacterOverride", 104); other != 104) character = other;
    mission_speech(&activity, character, line, 0);
}

float Managers::fade() const { // the value 82D5BB80 posts for the slot
    const auto share = [](float part, float whole) { return whole > 0.f ? std::clamp(part / whole, 0.f, 1.f) : 1.f; };
    const auto& in = effects_[FadeIn];
    const auto& out = effects_[FadeOut];
    const auto& both = effects_[FadeOutFadeIn];
    float value = 0.f;
    if (in.active && in.left > 0.f) value = share(in.left, in.total);
    if (out.active) value = std::max(value, out.held ? 1.f : share(out.total - out.left, out.total));
    if (both.active && both.left > 0.f) value = std::max(value, share(std::min(both.left, both.total - both.left), both.total * 0.5f));
    return value;
}

float Managers::out_of_bounds() const { // cMsgOutOfBoundaryAmount (82D5BB80): the share of the time that is gone, nothing once it is over
    const auto& slot = effects_[OOB];
    return slot.active && !slot.resetting && slot.left > 0.f ? std::clamp((slot.total - slot.left) / slot.total, 0.f, 1.f) : 0.f;
}

// AI.RepositionAI: TeleportPlayer 82D54C90.
void Managers::teleport(Request request, float seconds) {
    if (seconds <= 0.001f && !transition_.running) return move(request);
    transition_.waiting.push_back(std::move(request));
    if (std::exchange(transition_.running, true)) return;
    transition_.half = seconds * 0.5f;
    start_effect(FadeOut, transition_.half);
}

void Managers::move(const Request& request) {
    const auto* id = request.args.empty() ? nullptr : std::get_if<float>(&request.args.front());
    host().request(request);
    teleports_pending_.push_back(id ? static_cast<int>(*id) : 0);
}

void Managers::update_screen() {
    // The teleport manager: an effect's end reaches it as a message (82D55940), so a tick after it happened. The screen stays
    // black for 30 ticks (82D55A20), here also until the game has put everyone down.
    const auto move_waiting = [&] { for (const auto& request : std::exchange(transition_.waiting, {})) move(request); };
    for (const int effect : std::exchange(transition_.ended, {})) {
        if (!transition_.running) break;
        if (effect == FadeOut) {
            move_waiting();
            transition_.black = 30;
        } else if (effect == FadeIn) {
            transition_.running = false;
            transition_.black = 0;
            move_waiting();
            runtime_.post(Message{hash32("cMsgTeleportTransitionFinished"), {}});
        }
    }
    // The skater's own arrival: cMsgSkaterTeleportComplete {PlayerID} (INFERRED sender: the simulation, once he is there).
    std::erase_if(teleports_pending_, [&](int player) {
        if (!host().finished("teleport:" + std::to_string(player))) return false;
        runtime_.post(Message{hash32("cMsgSkaterTeleportComplete"), {{"PlayerID", static_cast<float>(player)}}});
        return true;
    });
    if (transition_.black > 0 && teleports_pending_.empty() && --transition_.black == 0) start_effect(FadeIn, transition_.half);
    // The effects manager 82D5BB80, 60 Hz.
    for (int effect = 0; effect < 4; ++effect) {
        auto& slot = effects_[static_cast<std::size_t>(effect)];
        if (slot.resetting) {
            slot = {};
            effect_finished(effect);
        } else if (slot.active && slot.linger > 0) {
            if (--slot.linger == 0) reset_effect(static_cast<Effect>(effect));
        } else if (slot.active) {
            slot.left -= 1.f / 60.f;
            if (slot.left > 0.f) continue;
            if (effect != FadeOut) slot.linger = 5;
            else if (!std::exchange(slot.held, true)) effect_finished(FadeOut);
        }
    }
}

// ------------------------------------------------------------------------------------------------------- objectives
ObjectiveGroup* Managers::group(const void* pointer) const {
    for (const auto& g : groups_)
        if (g.get() == pointer) return g.get();
    return nullptr;
}

// ---- evaluation: the challenge's own predicates ---------------------------------------------------------------------
void Managers::attach(ObjectiveGroup& group) {
    if (!catalog_ || !group.activity || group.objectives.empty()) return;
    // The predicates run on the local player's telemetry: another skater's group (a 1-Up opponent's MakeObjectives(id)) is
    // completed by the game (Managers::complete) when that skater scores.
    if (group.player > 0) return;
    const auto* mission = catalog_->find(group.activity->id);
    if (!mission) return;
    missions::ObjectiveRuntime* runtime = nullptr;
    if (const auto it = adopted_.find(group.activity); it != adopted_.end()) {
        runtime = it->second; // the game's own
    } else {
        auto& owned = runtimes_[group.activity];
        if (!owned) {
            try {
                owned = std::make_unique<missions::ObjectiveRuntime>(*mission);
                owned->close_groups();
            } catch (const std::exception& error) {
                if (runtime_.log) runtime_.log(std::string("CHALLENGE_OBJECTIVES ") + group.activity->id + ": the predicates do not load (" + error.what() + "); objectives only complete when forced");
                runtimes_.erase(group.activity);
                return;
            }
        }
        runtime = owned.get();
    }
    if (!runtime) return;
    // The runtime group with the same objectives in the same order (the catalogue names an objective by its record name;
    // the record's key is the hash of that name).
    for (std::size_t candidate = 0; candidate < runtime->group_count(); ++candidate) {
        const auto& members = runtime->group_objectives(candidate);
        if (members.size() != group.objectives.size()) continue;
        bool same = true;
        for (std::size_t k = 0; k < members.size() && same; ++k)
            same = group.objectives[k].record && members[k] < mission->objectives.size() &&
                   assets::attrib_hash64(std::string_view(mission->objectives[members[k]].name).substr(0, mission->objectives[members[k]].name.find('@'))) == group.objectives[k].record.collection->key;
        if (!same) continue;
        group.runtime = runtime;
        group.runtime_group = candidate;
        return;
    }
    if (runtime_.log) runtime_.log("CHALLENGE_OBJECTIVES " + group.activity->id + ": no catalogue group matches this objective group; its objectives only complete when forced");
}

// challenge_objective attr 0x569C8C0B (the low word of its key; the byte is 1 when the completion gets a highlight).
Managers::PlaybackScene Managers::playback_scene(std::span<const std::uint8_t> raw, std::span<const std::uint8_t> heap, std::size_t at) {
    PlaybackScene out;
    if (raw.size() < at + 0x2C) return out;
    if (const auto pointer = be32(raw, at); pointer && pointer < heap.size()) {
        const auto* begin = reinterpret_cast<const char*>(heap.data()) + pointer;
        const auto* end = reinterpret_cast<const char*>(heap.data()) + heap.size();
        out.scene.assign(begin, std::find(begin, end, '\0'));
    }
    if (raw[at + 6]) {
        out.located = true;
        std::size_t k = 0;
        for (const std::size_t offset : {0x10u, 0x14u, 0x18u, 0x20u, 0x24u, 0x28u}) out.where[k++] = std::bit_cast<float>(be32(raw, at + offset));
    }
    return out;
}

bool Managers::requires_highlight(const ObjectiveItem& objective) const {
    for (auto ref = objective.record; ref; ref = runtime_.db().parent(ref))
        for (const auto& value : ref.collection->values)
            if (static_cast<std::uint32_t>(value.field) == 0x569C8C0Bu && !value.array) return !value.raw.empty() && value.raw[0] == 1;
    return false;
}

// What the group's predicates did since the last call: their messages (queued) and presentations, then the statuses.
void Managers::sync_group(ObjectiveGroup& group) {
    if (!group.runtime) return;
    using Kind = missions::RuntimeEvent::Kind;
    for (const auto& event : group.runtime->take_group_events(group.runtime_group)) {
        if (event.kind == Kind::presentation) { // a presentation group an objective started: the host's
            Request request;
            request.name = "Objectives.PresentationGroup"; // {objective, source, then type, arg1, arg2 per event}
            request.activity = group.activity;
            request.args = {event.objective, event.source};
            for (const auto& one : event.events) {
                request.args.emplace_back(static_cast<float>(one.type));
                request.args.emplace_back(one.arg1);
                request.args.emplace_back(one.arg2);
            }
            host().request(request);
        } else if (event.kind == Kind::complete) {
            const auto& objective = group.objectives.at(static_cast<std::size_t>(event.index));
            runtime_.post(Message{hash32("cMsgObjectiveComplete"),
                                  {{"ObjectiveGroup", LightPointer{&group}}, {"ObjectiveIndex", static_cast<float>(event.index)}, {"RequiresHighlight", requires_highlight(objective)},
                                   {"IsPointObjective", objective.points}}});
        } else if (event.kind == Kind::all_complete) {
            runtime_.post(Message{hash32("cMsgAllObjectiveComplete"), {{"ObjectiveGroup", LightPointer{&group}}}});
        } else if (event.kind == Kind::failed) {
            fail(group, event.index, event.failed_index);
        } else if (event.kind == Kind::points_added) { // (a Hall of Meat's score box)
            runtime_.post(Message{hash32("cMsgObjectivePointsAdded"), {{"ObjectiveGroup", LightPointer{&group}}, {"ObjectiveIndex", static_cast<float>(event.index)}}});
        } else { // only the points objective is left and the banked score is too low (0xE3DF06AE)
            runtime_.post(Message{hash32("cMsgDidNotGetEnoughPoints"), {{"ObjectiveGroup", LightPointer{&group}}, {"PlayerID", static_cast<float>(group.player < 0 ? 0 : group.player)}}});
        }
    }
    for (std::size_t i = 0; i < group.objectives.size(); ++i) group.objectives[i].state = static_cast<ObjectiveState>(static_cast<int>(group.runtime->group_status(group.runtime_group, i)));
}

void Managers::evaluate(const missions::Frame& frame) {
    for (auto& [activity, runtime] : runtimes_) {
        try {
            runtime->update(frame);
        } catch (const std::exception& error) {
            if (runtime_.log) runtime_.log(std::string("CHALLENGE_OBJECTIVES ") + activity->id + ": evaluation error: " + error.what());
            continue;
        }
        // What the objective scripts asked of the game (ObjectDropper.SetCatalogFilter, Terrain.Lock ...).
        for (auto& [name, args] : runtime->take_requests()) {
            Request request;
            request.name = name;
            request.activity = activity;
            for (const auto& arg : args) {
                if (const auto* b = std::get_if<bool>(&arg)) request.args.emplace_back(*b);
                else if (const auto* n = std::get_if<double>(&arg)) request.args.emplace_back(static_cast<float>(*n));
                else if (const auto* t = std::get_if<std::string>(&arg)) request.args.emplace_back(*t);
                else request.args.emplace_back(std::monostate{});
            }
            host().request(request);
        }
    }
    sync();
}

void Managers::adopt(Activity& activity, missions::ObjectiveRuntime* external) {
    for (const auto& group : groups_)
        if (group->activity == &activity) group->runtime = nullptr; // the old runtime is going away
    runtimes_.erase(&activity);
    if (!external) {
        adopted_.erase(&activity);
        return;
    }
    adopted_[&activity] = external;
    external->close_groups(); // until the graph makes its groups
}

void Managers::sync() {
    for (const auto& group : groups_) sync_group(*group);
}

// cHighlightGroup::PlayHighlightGroup 0x82BCDDE8 (in a given order: 0x82BCE3C8): one highlight after the other, each the replay of its frames
// by a scene of the game (HighlightReel.PlayScene: reel id, scene, located, position, direction, first and last frame). The reel is over
// when the game has played them (finished("reel:<id>")); one without a highlight completes at once (the message is sent, not queued).
int Managers::play_reel(Handle* reel, const std::vector<Pin>& pins) {
    if (!reel || pins.empty()) {
        runtime_.send(Message{hash32("cMsgHighlightReelComplete"), {}});
        return 0;
    }
    for (const auto& pin : pins) {
        if (pin.scene.scene.empty()) continue;
        Request play;
        play.name = "HighlightReel.PlayScene";
        play.activity = runtime_.current();
        play.args = {static_cast<float>(reel->id), pin.scene.scene, pin.scene.located};
        for (const float v : pin.scene.where) play.args.emplace_back(v);
        for (const int frame : {pin.start, pin.end}) play.args.emplace_back(static_cast<float>(frame));
        host().request(play);
        reel_scene_held_ = true;
    }
    reel->started = true;
    running_reels_.push_back(reel);
    return 0;
}

std::vector<std::array<int, 2>> Managers::pinned_frames() const {
    std::vector<std::array<int, 2>> out;
    for (const auto& h : handles_)
        for (const auto& pin : h->pins) out.push_back({pin.start, pin.end});
    return out;
}

void Managers::shutdown(Activity& activity) {
    std::erase_if(groups_, [&](const auto& g) { return g->activity == &activity; });
    std::erase_if(running_presentations_, [&](const Handle* h) { return h->activity == &activity; });
    std::erase_if(running_reels_, [&](const Handle* h) { return h->activity == &activity; });
    std::erase_if(handles_, [&](const auto& h) { return h->activity == &activity; });
    std::erase_if(hud_groups_, [&](const HudGroup& g) { return g.activity == &activity; });
    std::erase_if(transition_.waiting, [&](const Request& r) { return r.activity == &activity; });
    runtimes_.erase(&activity);
    adopted_.erase(&activity);
}

void Managers::activate(ObjectiveGroup& group) {
    if (group.runtime) return sync_group(group); // the predicates' runtime runs the flow itself (the same ActivateObjectives rule)
    const auto activate_one = [&](std::size_t index) {
        auto& objective = group.objectives[index];
        if (objective.state != ObjectiveState::disabled) return;
        // cChallengeObjective::ActivateObjective 0x82C75850: Disabled -> Active when ActivationMode is 0, else Enabled.
        int mode = 0;
        if (const auto* value = field_of_type(runtime_, objective.record, "Sk8::Challenge::eTriggerActivationMode"); value && !value->array) mode = value->as_int32();
        objective.state = mode == 0 ? ObjectiveState::active : ObjectiveState::enabled;
    };
    int live = 0;
    for (std::size_t i = 0; i < group.objectives.size(); ++i) {
        auto& objective = group.objectives[i];
        if (objective.points) continue; // the points objective is activated last
        if (group.flow_type == 0) {
            activate_one(i);
        } else if (group.flow_type == 2) {
            if (static_cast<int>(i) < group.flow_count) activate_one(i);
        } else { // sequential: objectives are live until `count` of them are; later ones go back to Disabled
            if (objective.state == ObjectiveState::complete || objective.state == ObjectiveState::failed) continue;
            if (live < group.flow_count) {
                activate_one(i);
                ++live;
            } else if (objective.state == ObjectiveState::enabled || objective.state == ObjectiveState::active) {
                objective.state = ObjectiveState::disabled;
            }
        }
    }
    for (std::size_t i = 0; i < group.objectives.size(); ++i)
        if (group.objectives[i].points) activate_one(i);
}

void Managers::complete(ObjectiveGroup& group, int index, bool requires_highlight) {
    if (index < 0 || index >= static_cast<int>(group.objectives.size())) return;
    auto& objective = group.objectives[static_cast<std::size_t>(index)];
    if (objective.state == ObjectiveState::complete) return;
    if (group.runtime) { // the runtime completes it and runs the flow
        group.runtime->set_group_status(group.runtime_group, static_cast<std::size_t>(index), missions::ObjectiveStatus::complete);
        return sync_group(group);
    }
    objective.state = ObjectiveState::complete;
    runtime_.post(Message{hash32("cMsgObjectiveComplete"),
                          {{"ObjectiveGroup", LightPointer{&group}}, {"ObjectiveIndex", static_cast<float>(index)}, {"RequiresHighlight", requires_highlight},
                           {"IsPointObjective", objective.points}}});
    const bool all = std::all_of(group.objectives.begin(), group.objectives.end(), [](const ObjectiveItem& o) { return o.state == ObjectiveState::complete; });
    if (all) runtime_.post(Message{hash32("cMsgAllObjectiveComplete"), {{"ObjectiveGroup", LightPointer{&group}}}});
    activate(group);
}

void Managers::fail(ObjectiveGroup& group, int index, int failed_index) {
    runtime_.post(Message{hash32("cMsgObjectiveFailed"),
                          {{"ObjectiveGroup", LightPointer{&group}}, {"ObjectiveIndex", static_cast<float>(index)}, {"FailedIndex", static_cast<float>(failed_index)}}});
}

void Managers::bind_objectives() {
    const auto read_flow = [this](ObjectiveGroup& group) {
        // challenges.ObjectiveFlow (tObjectiveFlow {type, count}); absent: {0, 1}.
        if (const auto* flow = attribute(runtime_, *group.activity, "ObjectiveFlow"); flow && !flow->array && flow->raw.size() >= 8) {
            group.flow_type = static_cast<int>(be32(flow->raw, 0));
            group.flow_count = static_cast<int>(be32(flow->raw, 4));
        }
    };
    const auto new_group = [this, read_flow](Activity* activity, int player) {
        auto& group = groups_.emplace_back(std::make_unique<ObjectiveGroup>());
        group->activity = activity;
        group->player = player;
        read_flow(*group);
        return group.get();
    };
    const auto add_objectives = [this](ObjectiveGroup& group, const Ref& owner, const assets::AttribValue& list) {
        for (const auto& ref : runtime_.db().follow_all(owner, list)) {
            ObjectiveItem item;
            item.record = ref;
            group.objectives.push_back(std::move(item));
        }
    };
    const auto add_points = [](ObjectiveGroup& group, int points) {
        if (points <= 0) return;
        group.points_requirement = points;
        ObjectiveItem item;
        item.points = true;
        group.objectives.push_back(std::move(item));
    };
    // Objectives.MakeObjectives(player = -1, attribName = "Objectives", displayMask = 0) 0x82C609B8: the activity's array of
    // challenge_objective references; an existing group of the same (activity, player) is returned as is.
    runtime_.bind("Objectives", "MakeObjectives", [this, new_group, add_objectives](Call& call) {
        auto* activity = call.activity();
        if (!activity) return call.push(LightPointer{nullptr});
        const int player = call.integer(1, -1);
        for (const auto& g : groups_)
            if (g->activity == activity && g->player == player) return call.push(LightPointer{g.get()});
        auto* group = new_group(activity, player);
        Ref owner;
        if (const auto* list = attribute(runtime_, *activity, call.string(2, "Objectives"), &owner)) add_objectives(*group, owner, *list);
        attach(*group);
        if (group->runtime) group->runtime->make_group(group->runtime_group, true);
        activate(*group);
        return call.push(LightPointer{group});
    });
    // Objectives.MakeObjectivesFromGroup(player = -1, index (1-based), attribName, displayMask = 0, guide lines = true, hints = true)
    // 0x82C60CC0: element `index` of the array `attribName` (ObjectivesOwned / ObjectivesKilledIt) references a
    // challenge_objectives_group whose Objectives are added; always a new group.
    runtime_.bind("Objectives", "MakeObjectivesFromGroup", [this, new_group, add_objectives, add_points](Call& call) {
        auto* activity = call.activity();
        if (!activity) return call.push(LightPointer{nullptr});
        auto* group = new_group(activity, call.integer(1, -1));
        Ref owner;
        const auto* list = attribute(runtime_, *activity, call.string(3), &owner);
        const int element = call.integer(2) - 1;
        if (list && list->array && element >= 0 && element < static_cast<int>(list->array->items.size())) {
            const auto record = runtime_.db().follow(owner, list->array->items[static_cast<std::size_t>(element)], list->heap);
            Ref objectives_owner;
            if (const auto* objectives = runtime_.db().field(record, assets::attrib_hash64("Objectives"), &objectives_owner)) add_objectives(*group, objectives_owner, *objectives);
            attach(*group);
            // The group's PointRequirement (the Owned / Kill It score target): INFERRED field name (research/CAREER_CHAIN.md 11).
            if (const auto* points = runtime_.db().field(record, assets::attrib_hash64("PointRequirement")); points && !points->array) add_points(*group, points->as_int32());
        }
        if (group->runtime) group->runtime->make_group(group->runtime_group, call.boolean(6, true), call.boolean(5, true));
        activate(*group);
        return call.push(LightPointer{group});
    });
    // Objectives.CreateObjectiveGroup(player = -1, killed = false, displayMask = 0) 0x82C61A10: an empty group (or the existing
    // one of that player); objectives come with AddObjective.
    runtime_.bind("Objectives", "CreateObjectiveGroup", [this, new_group](Call& call) {
        auto* activity = call.activity();
        if (!activity) return call.push(LightPointer{nullptr});
        const int player = call.integer(1, -1);
        for (const auto& g : groups_)
            if (g->activity == activity && g->player == player) return call.push(LightPointer{g.get()});
        return call.push(LightPointer{new_group(activity, player)});
    });
    runtime_.bind("Objectives", "AddObjective", [this](Call& call) { // (group, objective RefSpec) 0x82C61BC8
        if (auto* g = group(call.pointer(1))) {
            ObjectiveItem item;
            item.record = call.refspec(2);
            g->objectives.push_back(std::move(item));
            activate(*g);
        }
        return 0;
    });
    runtime_.bind("Objectives", "DeleteObjectiveGroup", [this](Call& call) { // 0x82C61B78: unknown pointers are ignored
        const auto* g = group(call.pointer(1));
        if (g && g->runtime) g->runtime->set_group_evaluation(g->runtime_group, false);
        std::erase_if(groups_, [&](const auto& other) { return other.get() == g; });
        return 0;
    });
    // 0x82C61158: every objective whose activation mode is 1 becomes Active.
    runtime_.bind("Objectives", "ActivateChallengeStartObjectives", [this](Call& call) {
        auto* g = group(call.pointer(1));
        if (!g) return 0;
        if (g->runtime) {
            g->runtime->start_group(g->runtime_group);
            sync_group(*g);
            return 0;
        }
        for (auto& objective : g->objectives)
            if (const auto* value = field_of_type(runtime_, objective.record, "Sk8::Challenge::eTriggerActivationMode"); value && !value->array && value->as_int32() == 1) objective.state = ObjectiveState::active;
        return 0;
    });
    // (group, cumulative = true) 0x82C6F430: every objective Disabled, its data cleared (cumulative: its points too), then the flow again.
    runtime_.bind("Objectives", "ResetObjectives", [this](Call& call) {
        if (auto* g = group(call.pointer(1))) {
            const bool cumulative = call.boolean(2, true);
            if (g->runtime) g->runtime->reset_group(g->runtime_group, cumulative);
            for (auto& objective : g->objectives) {
                objective.state = ObjectiveState::disabled;
                if (cumulative) objective.accumulated = 0.f;
            }
            activate(*g);
        }
        return 0;
    });
    // (group, index = 0, cumulative = true, status = true) 0x82C6F4D0: the objective's data; with `status` a completed or failed one is
    // live again (0x82C75740); then the flow.
    runtime_.bind("Objectives", "ResetObjective", [this](Call& call) {
        auto* g = group(call.pointer(1));
        const int index = call.integer(2, 0);
        if (!g || index < 0 || index >= static_cast<int>(g->objectives.size())) return 0;
        const bool cumulative = call.boolean(3, true), status = call.boolean(4, true);
        if (g->runtime) g->runtime->reset_objective(g->runtime_group, static_cast<std::size_t>(index), cumulative, status);
        auto& objective = g->objectives[static_cast<std::size_t>(index)];
        if (cumulative) objective.accumulated = 0.f;
        if (status && (objective.state == ObjectiveState::complete || objective.state == ObjectiveState::failed)) objective.state = ObjectiveState::active;
        activate(*g);
        return 0;
    });
    runtime_.bind("Objectives", "SetEvaluationStatus", [this](Call& call) {
        if (auto* g = group(call.pointer(1))) {
            g->evaluate = call.boolean(2);
            if (g->runtime) g->runtime->set_group_evaluation(g->runtime_group, g->evaluate);
        }
        return 0;
    });
    runtime_.bind("Objectives", "FailAllObjectiveStatus", [this](Call& call) { // 0x82C6F540: status only, no message
        if (auto* g = group(call.pointer(1)))
            for (std::size_t i = 0; i < g->objectives.size(); ++i)
                if (g->objectives[i].state != ObjectiveState::disabled) {
                    g->objectives[i].state = ObjectiveState::failed;
                    if (g->runtime) g->runtime->set_group_status(g->runtime_group, i, missions::ObjectiveStatus::failed);
                }
        return 0;
    });
    runtime_.bind("Objectives", "ForceObjectiveComplete", [this](Call& call) {
        if (auto* g = group(call.pointer(1))) complete(*g, call.integer(2));
        return 0;
    });
    runtime_.bind("Objectives", "ForcePointsObjectiveComplete", [this](Call& call) {
        if (auto* g = group(call.pointer(1)))
            for (std::size_t i = 0; i < g->objectives.size(); ++i)
                if (g->objectives[i].points) complete(*g, static_cast<int>(i));
        return 0;
    });
    runtime_.bind("Objectives", "ChangeObjectivePointsRequirement", [this](Call& call) {
        if (auto* g = group(call.pointer(1))) {
            g->points_requirement = call.integer(2, 0);
            if (g->runtime) g->runtime->set_group_point_requirement(g->runtime_group, static_cast<std::uint32_t>(g->points_requirement < 0 ? 0 : g->points_requirement));
        }
        return 0;
    });
    runtime_.bind("Objectives", "GetTotalNumObjectives", [this](Call& call) {
        const auto* g = group(call.pointer(1));
        return call.push(g ? static_cast<int>(g->objectives.size()) : 0);
    });
    // GetNumCompletedObjectives(group, includePoints = true, includeFractional = true) 0x82C6F5A8
    runtime_.bind("Objectives", "GetCurrentNumCompletedObjectives", [this](Call& call) {
        int count = 0;
        const auto* g = group(call.pointer(1));
        if (g && g->runtime) return call.push(g->runtime->group_completed(g->runtime_group, call.boolean(2, true), call.boolean(3, true)));
        if (g)
            for (const auto& objective : g->objectives)
                if (objective.state == ObjectiveState::complete && (!objective.points || call.boolean(2, true))) ++count;
        return call.push(count);
    });
    runtime_.bind("Objectives", "GetNumCompletedObjectivesForScoring", [this](Call& call) {
        int count = 0;
        if (const auto* g = group(call.pointer(1)))
            for (const auto& objective : g->objectives)
                if (objective.state == ObjectiveState::complete && !objective.points) ++count;
        return call.push(count);
    });
    runtime_.bind("Objectives", "GetAccumulatedPoints", [this](Call& call) {
        float sum = 0.f;
        if (const auto* g = group(call.pointer(1))) {
            if (g->runtime) return call.push(static_cast<float>(g->runtime->group_points(g->runtime_group))); // the predicates' own banked score
            for (const auto& objective : g->objectives) sum += objective.accumulated;
        }
        return call.push(sum);
    });
    // 0x82C61900: the pending unique trick joins the list; returns the list size.
    runtime_.bind("Objectives", "AddLastUniqueTrickToList", [this](Call& call) {
        const auto* g = group(call.pointer(1));
        return call.push(g && g->runtime ? static_cast<int>(g->runtime->add_unique_trick(g->runtime_group)) : 0);
    });
    // (group, ObjectiveIndex, FailedIndex) 0x82C61668 -> the failure objective's HAL text; nil when it has none
    runtime_.bind("Objectives", "GetObjectiveFailureHALText", [this](Call& call) {
        const auto* g = group(call.pointer(1));
        const auto text = g && g->runtime ? g->runtime->failure_text(g->runtime_group, static_cast<std::size_t>(call.integer(2, 0)), static_cast<std::size_t>(call.integer(3, 0))) : std::string{};
        return text.empty() ? call.push(std::monostate{}) : call.push(text);
    });
    // 0x82C60540: the objectives whose challenge_objective attr 0x569C8C0B (RequiresHighlight) byte is 1.
    runtime_.bind("Objectives", "GetNumObjectivesRequiresHighlight", [this](Call& call) {
        int count = 0;
        if (const auto* g = group(call.pointer(1)))
            for (const auto& objective : g->objectives) count += requires_highlight(objective);
        return call.push(count);
    });
    // the challenge counts the different tricks of a group (local data: a challenge_trick_group reference)
    runtime_.bind("Objectives", "IsTrackedUniqueTrickGroup", [this](Call& call) {
        auto* activity = call.activity();
        Ref owner;
        const auto* tricks = activity ? attribute(runtime_, *activity, std::uint64_t{0x70DB0D8920D16EFEull}, &owner) : nullptr;
        return call.push(tricks && !tricks->array && runtime_.db().follow(owner, tricks->raw, tricks->heap));
    });
    // (group, index) -> the objective's NIS playback definition (a struct pointer NIS.GetPhotoNISCount reads); the game's, else nil.
    // RECOVERED (session notes photo-outro-flow.md): the objective record's HighlightDefinition, its success definition
    // (+16; the failure one, +80, with a third argument). nil when the objective has none.
    runtime_.bind("Objectives", "GetObjectiveNISPlaybackDefinition", [this](Call& call) {
        const auto* g = group(call.pointer(1));
        const int index = call.integer(2, 0);
        if (g && index >= 0 && static_cast<std::size_t>(index) < g->objectives.size() && g->objectives[static_cast<std::size_t>(index)].record)
            if (const auto* value = runtime_.db().field(g->objectives[static_cast<std::size_t>(index)].record, std::uint64_t{0x928F9D693922D585ull});
                value && !value->array && value->raw.size() >= 144) {
                auto def = playback_scene(value->raw, value->heap, call.boolean(3, false) ? 80 : 16);
                if (!def.scene.empty()) {
                    photo_defs_.push_back(std::move(def));
                    return call.push(LightPointer{&photo_defs_.back()});
                }
            }
        return call.push(std::monostate{});
    });
    runtime_.bind("Objectives", "ChangeObjectiveText", [this](Call& call) { // (group, index from 0, text id)
        const auto* g = group(call.pointer(1));
        return call.push(g && g->runtime && g->runtime->set_group_text(g->runtime_group, static_cast<std::size_t>(call.integer(2, 0)), call.string(3)));
    });
}

// --------------------------------------------------------------------------------------------------------------- HUD
void Managers::bind_hud() {
    // HUD2.CreateGroup(name, count, {eHUDComponent ...}) -> group handle. hudloaded follows from update().
    runtime_.bind("HUD2", "CreateGroup", [this](Call& call) {
        auto request = make_request("HUD2.CreateGroup", call);
        HudGroup group;
        group.name = call.string(1);
        group.activity = request.activity;
        const auto count = static_cast<std::size_t>(std::max(0, call.integer(2)));
        for (std::size_t i = 0; i < request.list.size() && i < count; ++i) group.components.push_back(static_cast<int>(request.list[i]));
        std::erase_if(hud_groups_, [&](const HudGroup& g) { return g.name == group.name; });
        hud_groups_.push_back(std::move(group));
        host().request(request);
        return call.push(LightPointer{make_handle(kHud, request.activity)});
    });
    runtime_.bind("HUD2", "GetGroupHash", [](Call& call) { return call.push(hud_group_hash(call.string(1))); });
    runtime_.bind("HUD2", "DeleteGroup", [this](Call& call) {
        const auto name = call.string(1);
        std::erase_if(hud_groups_, [&](const HudGroup& g) { return g.name == name; });
        host().request(make_request("HUD2.DeleteGroup", call));
        return 0;
    });
    for (const char* name : {"ABDHUDClearList", "DPOSetIcon", "DPOSetParams", "SetABDGestureVisible", "SetActiveGroup", "SetupDistanceHUDData",
                             "Show", "ShowCentralMessage", "ShowCustomCentralMessage", "ShowModifiedCentralMessage", "ShowTrickDisplayContext",
                             "StartCountdown", "StartTimer"})
        forward("HUD2", name);
    // (HUD group's name, goal group) 0x82852730: the first five tricks the film has counted; the host gets their scoring_trick names
    runtime_.bind("HUD2", "ABDHUDRefreshFilmTrickList", [this](Call& call) {
        const auto* g = group(call.pointer(2));
        if (!g || !g->runtime) return 0;
        Request request{"HUD2.ABDHUDRefreshFilmTrickList", {}, {}, g->activity};
        for (const auto& trick : g->runtime->unique_tricks(g->runtime_group))
            if (request.args.size() < 5) request.args.emplace_back(trick);
        host().request(request);
        return 0;
    });
    // (activity, goal group, HUD group's name) 0x82851C48: the goals the objective card lists; the host gets the runtime's group
    runtime_.bind("HUD2", "SetupObjectiveHUDData", [this](Call& call) {
        if (const auto* g = group(call.pointer(2)); g && g->runtime) host().request(Request{"HUD2.SetupObjectiveHUDData", {static_cast<float>(g->runtime_group)}, {}, g->activity});
        return 0;
    });
    // FrontEnd results / end screen: stored for the host, and forwarded.
    runtime_.bind("FrontEnd", "Results_SetActiveResultsMenu", [this](Call& call) {
        results_ = Results{};
        results_.group_type = call.integer(1, 0);
        host().request(make_request("FrontEnd.Results_SetActiveResultsMenu", call));
        return 0;
    });
    runtime_.bind("FrontEnd", "Results_SetMainTitle", [this](Call& call) {
        results_.title = call.string(1);
        host().request(make_request("FrontEnd.Results_SetMainTitle", call));
        return 0;
    });
    runtime_.bind("FrontEnd", "Results_SetColTitle", [this](Call& call) {
        const auto column = static_cast<std::size_t>(std::clamp(call.integer(1), 0, 15));
        if (results_.columns.size() <= column) results_.columns.resize(column + 1);
        results_.columns[column] = call.string(2);
        host().request(make_request("FrontEnd.Results_SetColTitle", call));
        return 0;
    });
    runtime_.bind("FrontEnd", "Results_SetNumPlayers", [this](Call& call) {
        results_.players = call.integer(1);
        host().request(make_request("FrontEnd.Results_SetNumPlayers", call));
        return 0;
    });
    runtime_.bind("FrontEnd", "Results_SetResultsMenuType", [this](Call& call) {
        results_.menu_type = call.integer(1);
        host().request(make_request("FrontEnd.Results_SetResultsMenuType", call));
        return 0;
    });
    runtime_.bind("FrontEnd", "SetEndChallengeOption", [this](Call& call) { // (slot, eSk8BEEndMissionOptions)
        const auto slot = static_cast<std::size_t>(std::clamp(call.integer(1), 0, 7));
        if (results_.end_options.size() <= slot) results_.end_options.resize(slot + 1, -1);
        results_.end_options[slot] = call.integer(2);
        host().request(make_request("FrontEnd.SetEndChallengeOption", call));
        return 0;
    });
    // The dialog's answer comes back from the host as hudcontinue / hudretry (cMsgHUDContinue 0x1E053B88, cMsgHUDRetry 0xB17FDD0C).
    forward("FrontEnd", "OpenContinueRetryDialog");
}

// ------------------------------------------------------------------------------------------------------ presentation
void Managers::bind_presentation() {
    runtime_.bind("ChallengePresentation", "AddPresentationGroup", [this](Call& call) { return call.push(LightPointer{make_handle(kPresentation, call.activity(1))}); });
    runtime_.bind("ChallengePresentation", "AddPresentationEvent", [this](Call& call) { // (group, event struct pointer); at most 16
        if (auto* h = handle(call.pointer(1), kPresentation); h && h->events.size() < 16) h->events.push_back(call.pointer(2));
        return 0;
    });
    // cChallengePresentationDirector::StartPresentation 0x82DBACA0: the events in order; the finish is announced from update().
    runtime_.bind("ChallengePresentation", "StartPresentation", [this](Call& call) {
        auto* h = handle(call.pointer(1), kPresentation);
        if (!h || h->started) return 0;
        Request request;
        request.name = "ChallengePresentation.StartPresentation";
        request.activity = h->activity;
        request.args.emplace_back(static_cast<float>(h->id));
        for (const auto* event : h->events) request.args.emplace_back(LightPointer{event});
        host().request(request);
        h->started = true;
        running_presentations_.push_back(h);
        return 0;
    });
    runtime_.bind("ChallengePresentation", "RemoveAllPresentationGroups", [this](Call& call) { // no message
        auto* activity = call.activity(1);
        std::erase_if(running_presentations_, [&](const Handle* h) { return h->activity == activity; });
        host().request(make_request("ChallengePresentation.RemoveAllPresentationGroups", call));
        std::erase_if(handles_, [&](const auto& h) { return h->kind == kPresentation && h->activity == activity; });
        return 0;
    });
    // HighlightReel
    runtime_.bind("HighlightReel", "CreateHighlightGroup", [this](Call& call) { return call.push(LightPointer{make_handle(kReel, call.activity(1))}); });
    runtime_.bind("HighlightReel", "DestroyHighlightGroup", [this](Call& call) {
        const auto* pointer = call.pointer(1);
        std::erase_if(running_reels_, [&](const Handle* h) { return h == pointer; });
        std::erase_if(handles_, [&](const auto& h) { return h.get() == pointer && h->kind == kReel; });
        return 0;
    });
    // AddHighlightUsingDefinition(group, tHighlightDefinition, failure, last frame, base frame = last, release the oldest when too long,
    // skater, seconds before, seconds after) 0x82BCCEB0 -> the pin's id, or -1 when the recording can not pin it. The recorded frames
    // [base - before, last + after] (cHighlightGroup::AddHighlight 0x82BCDAA8); the definition has the seconds (+0, +4) and the scene for a
    // success (+16) and a failure (+80). There are four pins at most (RequestPin 0x82DBF900), over at most 0.6 of the recording's 5400
    // frames (PinFrames 0x82DBE360, DataSysMan 0x82726170: 0.6 of its memory; INFERRED: every frame takes as much). Not ported: the
    // release (no script asks for it) and the other skaters' recordings (the scripts pin the local one's).
    runtime_.bind("HighlightReel", "AddHighlightUsingDefinition", [this](Call& call) {
        auto* h = handle(call.pointer(1), kReel);
        const auto definition = runtime_.element(call.pointer(2));
        const auto pinned = pinned_frames();
        if (!h || definition.bytes.size() < 144 || pinned.size() >= 4) return call.push(-1);
        const auto frames = [&](int argument, std::size_t field) {
            const float given = call.number(argument);
            return static_cast<int>((given > 0.f ? given : std::bit_cast<float>(be32(definition.bytes, field))) * 60.f);
        };
        const int last = call.integer(4), start = (std::max)(0, call.integer(5, last) - frames(8, 0)), end = last + frames(9, 4);
        int total = end - start;
        for (const auto& [from, to] : pinned) total += to - from;
        if (start >= last || total >= 3240) return call.push(-1);
        h->pins.push_back({++next_pin_, start, end, playback_scene(definition.bytes, definition.heap, call.boolean(3) ? 80 : 16)});
        return call.push(next_pin_);
    });
    runtime_.bind("HighlightReel", "GetNumberOfHighlights", [this](Call& call) {
        const auto* h = handle(call.pointer(1), kReel);
        return call.push(h ? static_cast<int>(h->pins.size()) : 0);
    });
    runtime_.bind("HighlightReel", "RemoveHighlight", [this](Call& call) {
        if (auto* h = handle(call.pointer(1), kReel)) std::erase_if(h->pins, [&](const Pin& pin) { return pin.id == call.integer(2); });
        return 0;
    });
    runtime_.bind("HighlightReel", "RemoveAllHighlights", [this](Call& call) {
        if (auto* h = handle(call.pointer(1), kReel)) h->pins.clear();
        return 0;
    });
    runtime_.bind("HighlightReel", "PlayHighlightReel", [this](Call& call) {
        auto* h = handle(call.pointer(1), kReel);
        return play_reel(h, h ? h->pins : std::vector<Pin>{});
    });
    // (group, count, pin ids) 0x82BCD2C0: only these highlights, in this order; an id that is not in the group is left out.
    runtime_.bind("HighlightReel", "PlayHighlightReelWithSpecifiedOrder", [this](Call& call) {
        auto* h = handle(call.pointer(1), kReel);
        std::vector<Pin> pins;
        const auto order = make_request("", call).list;
        for (std::size_t k = 0; h && k < order.size() && static_cast<int>(k) < call.integer(2); ++k)
            for (const auto& pin : h->pins)
                if (pin.id == static_cast<int>(order[k])) pins.push_back(pin);
        return play_reel(h, pins);
    });
    // VisualIndicators: the group is a handle; what is drawn is the host's.
    runtime_.bind("VisualIndicators", "CreateGroup", [this](Call& call) { return call.push(LightPointer{make_handle(kIndicators, call.activity())}); });
    runtime_.bind("VisualIndicators", "DeleteGroup", [this](Call& call) {
        host().request(make_request("VisualIndicators.DeleteGroup", call));
        const auto* pointer = call.pointer(1);
        std::erase_if(handles_, [&](const auto& h) { return h.get() == pointer && h->kind == kIndicators; });
        return 0;
    });
    for (const char* name : {"AddIndicator", "ClearAllIndicators", "RemoveIndicator", "ChangeIndicatorColour", "AddLocationIndicator", "AddTriggerIndicator",
                             "RemoveTriggerIndicator", "AddFollowIndicator", "RemoveFollowIndicator", "RemoveByType", "SetObjectiveVisualIndicator"})
        forward("VisualIndicators", name);
}

// ------------------------------------------------------------------------------------------------------------ actors
void Managers::bind_actors() {
    // AI.PinAI / UnpinAI(id): a flag on the actor; cMsgPinPlayer goes out only for the human (slot 0).
    runtime_.bind("AI", "PinAI", [this](Call& call) {
        if (const int id = call.integer(1); id >= 0 && id < 7) pinned_[id] = true;
        host().request(make_request("AI.PinAI", call));
        return 0;
    });
    runtime_.bind("AI", "UnpinAI", [this](Call& call) {
        if (const int id = call.integer(1); id >= 0 && id < 7) pinned_[id] = false;
        host().request(make_request("AI.UnpinAI", call));
        return 0;
    });
    runtime_.bind("AI", "LoadPaths", [](Call& call) { return call.push(0); }); // a stub in retail: returns 0
    // AI.RepositionAI(id, location, posID = id, marker = false, time = 1.0, makeLocal, offboard) 0x8284A950: see teleport()
    runtime_.bind("AI", "RepositionAI", [this](Call& call) {
        auto request = place_request("AI.RepositionAI", call);
        request.args.resize(std::max<std::size_t>(request.args.size(), 7));
        if (!std::holds_alternative<float>(request.args[2])) request.args[2] = static_cast<float>(call.integer(1));
        teleport(std::move(request), call.number(5, 1.f));
        return 0;
    });
    // AI.SpawnAIAtLocation(id, location) / UnspawnAI(id): the slot holds a skater (cMsgSpawnAi / cMsgUnspawnAi go to the sim).
    runtime_.bind("AI", "SpawnAIAtLocation", [this](Call& call) {
        if (const int id = call.integer(1); id >= 0 && id < 7) spawned_[id] = true;
        host().request(place_request("AI.SpawnAIAtLocation", call));
        spawns_pending_.push_back(call.integer(1));
        return 0;
    });
    runtime_.bind("AI", "UnspawnAI", [this](Call& call) {
        if (const int id = call.integer(1); id >= 0 && id < 7) spawned_[id] = false;
        host().request(make_request("AI.UnspawnAI", call));
        return 0;
    });
    // AI.GetNumCompetitors(self): the activity's number of AI competitors (attrib Num_Competitors = the Competitors array).
    runtime_.bind("AI", "GetNumCompetitors", [this](Call& call) {
        const auto* activity = call.activity(1);
        const auto* list = activity ? attribute(runtime_, *activity, "Competitors") : nullptr;
        return call.push(list && list->array ? static_cast<int>(list->array->count) : 0);
    });
    for (const char* name : {"StartPath", "UnloadPaths", "EnterAiBasedChallenge", "FilterReset", "SelectCharacters", "SetPreferredAIPathSkillLevel"}) forward("AI", name);
    runtime_.bind("Online", "GetSkaterName", [this](Call& call) { // the name in the player slot
        const auto answer = host().query(make_request("Online.GetSkaterName", call));
        if (answer) return call.push(*answer);
        // Without the game: a stand-in name for a spawned slot (the scripts concatenate it), nil for an empty one.
        const int id = call.integer(1);
        if (id >= 0 && id < 7 && (id == 0 || spawned_[id])) return call.push("Skater " + std::to_string(id));
        return call.push(std::monostate{});
    });
    runtime_.bind("Online", "GetTeam", [this](Call& call) { // the slot's 1-based team
        const auto answer = host().query(make_request("Online.GetTeam", call));
        return call.push(answer ? *answer : Value{1.f});
    });
    for (const char* name : {"SetActorIDs", "StartDistanceUpdates", "StopDistanceUpdates"}) forward("FollowTheLeader", name);
    runtime_.bind("FollowTheLeader", "GetDistance", [this](Call& call) {
        const auto answer = host().query(make_request("FollowTheLeader.GetDistance", call));
        return call.push(answer ? *answer : Value{0.f});
    });
    runtime_.bind("Entity", "DoesSkaterExist", [this](Call& call) { // the career human is slot 0
        const auto answer = host().query(make_request("Entity.DoesSkaterExist", call));
        const int id = call.integer(1);
        return call.push(answer ? *answer : Value{id == 0 || (id > 0 && id < 7 && spawned_[id])});
    });
}

// -------------------------------------------------------------------------------------------------------------- misc
void Managers::bind_misc() {
    // Challenge.GetChallengeType(self) 0x8283FEF0: the challenge's ChallengeType (eChallengeTypes) as a number.
    runtime_.bind("Challenge", "GetChallengeType", [this](Call& call) {
        const auto* activity = call.activity(1);
        const auto* value = activity ? attribute(runtime_, *activity, "ChallengeType") : nullptr;
        return call.push(value && !value->array ? value->as_int32() : 0);
    });
    const auto ask = [this](const char* module, const char* name, Value fallback) {
        const auto full = std::string(module) + "." + name;
        runtime_.bind(module, name, [this, full, fallback](Call& call) {
            const auto answer = host().query(make_request(full, call));
            return call.push(answer ? *answer : fallback);
        });
    };
    ask("Challenge", "IsReplayingChallenge", false);
    ask("Progression", "GetChallengeCompletionType", 0.f); // 0 not completed, 1 Owned, 2 Killed
    // ChallengeStatus.IsChallengePassed(name) / GetChallengeCompletionLevel(name): the career's stored status of any challenge
    // (the Own the Lot activities ask about their lot and its other activities). Level: 0 Owned, 1 Killed, 2 not completed.
    ask("ChallengeStatus", "IsChallengePassed", false);
    ask("ChallengeStatus", "GetChallengeCompletionLevel", 2.f);
    ask("Progression", "GetDesiredReplayType", 0.f);
    ask("ChallengeAsset", "IsChallengeAssetLoadComplete", true); // true when the activity has no load entry
    ask("SimulPlay", "GetSimulPlayCompletionType", 0.f);
    runtime_.bind("ChallengeReplay", "GetLastFrameNumberWritten", [this](Call& call) {
        const auto answer = host().query(make_request("ChallengeReplay.GetLastFrameNumberWritten", call));
        return call.push(answer ? *answer : Value{static_cast<float>(runtime_.frame())});
    });
    for (const char* name : {"NotifyChallengeRunning", "CloseLoadingScreen", "OpenLoadingScreen"}) forward("Challenge", name);
    for (const char* name : {"LockForPresentation", "UnlockFromPresentation"}) forward("Progression", name);
    // Pause.PauseSimulation / UnpauseSimulation return a stray count of 1 in TU3 with nothing pushed; the scripts ignore it.
    for (const char* name : {"DisablePauseMenuAndBackpack", "EnablePauseMenuAndBackpack", "PauseSimulation", "UnpauseSimulation"}) forward("Pause", name);
    for (const char* name : {"ClearSessionMarker", "DisableSetSessionMarker", "DisableUseSessionMarker", "EnableSetSessionMarker", "EnableUseSessionMarker", "SetSessionMarker"})
        forward("SessionMarker", name);
    for (const char* name : {"StartKilledItEffect", "StopKilledItEffect"}) forward("Effects", name);
    // Effects.StartEffect(effect, totalTime) 0x82D5B7B8, ResetEffect(effect) 0x82D5B860: cMsgEffectFinished {Effect} follows each
    runtime_.bind("Effects", "StartEffect", [this](Call& call) {
        host().request(make_request("Effects.StartEffect", call));
        if (const int effect = call.integer(1, 0); effect >= 0 && effect <= 3) start_effect(static_cast<Effect>(effect), call.number(2));
        return 0;
    });
    runtime_.bind("Effects", "ResetEffect", [this](Call& call) {
        host().request(make_request("Effects.ResetEffect", call));
        if (const int effect = call.integer(1, 0); effect >= 0 && effect <= 3) reset_effect(static_cast<Effect>(effect));
        return 0;
    });
    forward("HOM", "EnableHOMVisuals");
    // NIS.EnterNISUsingDefinition(def, transition = 0, bool, bool = true, bool) 0x828490C8: `def` is a tNISPlaybackDefinition
    // whose first dword points at the scene name. An empty name plays nothing and cMsgNISChallengeNotify {NotificationID = 1}
    // is SENT at once (so scripts that wait for the cutscene go on); else the cutscene starts and its end is announced from
    // update().
    runtime_.bind("NIS", "EnterNISUsingDefinition", [this](Call& call) {
        std::string scene;
        if (const auto element = runtime_.element(call.pointer(1)); element.bytes.size() >= 4)
            if (const auto pointer = be32(element.bytes, 0); pointer && pointer < element.heap.size()) {
                const auto* begin = reinterpret_cast<const char*>(element.heap.data()) + pointer;
                const auto* end = reinterpret_cast<const char*>(element.heap.data()) + element.heap.size();
                scene.assign(begin, std::find(begin, end, '\0'));
            }
        if (scene.empty()) {
            runtime_.send(Message{hash32("cMsgNISChallengeNotify"), {{"NotificationID", 1.f}}});
            return 0;
        }
        Request request;
        request.name = "NIS.EnterNISUsingDefinition";
        request.activity = runtime_.current();
        request.args = {scene, static_cast<float>(call.integer(2, 0)), call.boolean(3, false), call.boolean(4, true), call.boolean(5, false)};
        // tNISPlaybackDefinition +6 UseLocationOverride: the scene plays at LocationOverride (+0x10 position, +0x20 direction;
        // RunBasicNISDefinition 0x8285EE18 copies them into the playback overrides). Six more arguments then: x y z, dx dy dz.
        if (const auto element = runtime_.element(call.pointer(1)); element.bytes.size() >= 0x2C && element.bytes[6])
            for (const std::size_t at : {0x10u, 0x14u, 0x18u, 0x20u, 0x24u, 0x28u}) request.args.push_back(std::bit_cast<float>(be32(element.bytes, at)));
        host().request(request);
        nis_running_ = true;
        return 0;
    });
    // NIS.KillNIS 0x82849800: only when a cutscene runs: cMsgNISKill to the NIS manager, which then ends it (update()).
    runtime_.bind("NIS", "KillNIS", [this](Call& call) {
        if (nis_running_ || reel_scene_held_) host().request(make_request("NIS.KillNIS", call));
        reel_scene_held_ = false;
        return 0;
    });
    for (const char* name : {"PreloadNIS", "ClearPreloadedNIS", "ResetNISPlayerIndexes", "SubmitNISPlayerIndex"}) forward("NIS", name);
    // NIS.GetPhotoNISCount(def) / ...FromHighlightDefinition(HighlightDefinition, failure): the number of PhotoShot marks of
    // the definition's scene (TU3 0x8285F220). The game counts them in the scene's take; 0 without it.
    const auto photo_count = [this](const PlaybackScene& def) -> Value {
        if (def.scene.empty()) return 0.f;
        Request request;
        request.name = "NIS.GetPhotoNISCount";
        request.activity = runtime_.current();
        request.args = {def.scene};
        const auto answer = host().query(request);
        return answer ? *answer : Value{0.f};
    };
    runtime_.bind("NIS", "GetPhotoNISCount", [this, photo_count](Call& call) {
        const void* pointer = call.pointer(1);
        for (const auto& def : photo_defs_)
            if (&def == pointer) return call.push(photo_count(def));
        if (const auto element = runtime_.element(pointer); element.bytes.size() >= 0x2C) return call.push(photo_count(playback_scene(element.bytes, element.heap, 0)));
        return call.push(0.f);
    });
    runtime_.bind("NIS", "GetPhotoNISCountFromHighlightDefinition", [this, photo_count](Call& call) {
        if (const auto element = runtime_.element(call.pointer(1)); element.bytes.size() >= 144)
            return call.push(photo_count(playback_scene(element.bytes, element.heap, call.boolean(2, false) ? 80 : 16)));
        return call.push(0.f);
    });
    forward("Teleport", "TeleportLocalPlayerToSessionMarker");
    // The walk-in teleporters (graph `teleport`) and the goto: Teleport.ToWorldFileLocation 0x82D5C8F0, Popup.ShowYesNoPopup
    // 0x828556D8 (answered by cMsgHUDYes / cMsgHUDNo), Challenge.IsChallengeAboutToStartDuringLoad 0x82840318 (a flag at
    // 0x830B7C29) and IsSigningup 0x828403C0: both false unless the host says so (the goto compares with `false`). RECOVERED
    forward("Teleport", "ToWorldFileLocation");
    forward("Popup", "ShowYesNoPopup");
    ask("Challenge", "IsChallengeAboutToStartDuringLoad", false);
    ask("Challenge", "IsSigningup", false);
    // ==== career story ==== ChallengeSpeech (session notes challenge-speech-report.md 1.2, TU3 82843468..828440E0): every
    // native ends in AudioSystem::PlayMissionSpeech(character, id, param). A record argument is a tSpeechInfo (BE int32
    // character, BE int16 id); character 104 or id 0 = nothing. The game gets ChallengeSpeech.PlayMissionSpeech(character,
    // id, param). The player-index variants (playerID >= 0: a skater's own voice) are only forwarded.
    const auto activity_int = [this](std::string_view field, int fallback) { return this->activity_int(runtime_.current(), field, fallback); };
    const auto mission_speech = [this](int character, int id, int param) { this->mission_speech(runtime_.current(), character, id, param); };
    const auto speech_info = [this](const void* pointer) -> std::optional<std::pair<int, int>> {
        const auto element = runtime_.element(pointer);
        if (element.bytes.size() < 6) return std::nullopt;
        return std::pair<int, int>{static_cast<int>(be32(element.bytes, 0)), static_cast<int>(static_cast<std::int16_t>(std::uint16_t(element.bytes[4]) << 8 | element.bytes[5]))};
    };
    for (const bool with_override : {false, true}) {
        const char* name = with_override ? "PlayNPCSpeechUsingOverrideAttribute" : "PlayNPCSpeechUsingAttribute";
        runtime_.bind("ChallengeSpeech", name, [this, name, with_override, mission_speech, speech_info, activity_int](Call& call) {
            host().request(make_request(std::string("ChallengeSpeech.") + name, call));
            auto info = speech_info(call.pointer(1));
            if (!info && with_override) info = std::pair<int, int>{40, 0}; // (the default record: the camera man, no line)
            if (!info || call.integer(2, -1) >= 0) return 0;
            int character = info->first;
            // PlayNPCSpeechOverrideHelper 828437D0: an Unknown (39) speaker is the activity's AudioCharacterOverride
            if (with_override && character == 39)
                if (const int other = activity_int("AudioCharacterOverride", 104); other != 104) character = other;
            mission_speech(character, info->second, call.integer(3, -1));
            return 0;
        });
    }
    runtime_.bind("ChallengeSpeech", "PlayNPCSpeech", [mission_speech](Call& call) { mission_speech(call.integer(1), call.integer(2), 0); return 0; });
    runtime_.bind("ChallengeSpeech", "PlayCameramanSpeech", [mission_speech](Call& call) { mission_speech(40, call.integer(1), 0); return 0; });
    runtime_.bind("ChallengeSpeech", "PlayPhotographerSpeech", [mission_speech, activity_int](Call& call) { mission_speech(activity_int("HostCharacter", 104), call.integer(1), 0); return 0; });
    // PlayNPCSpeechUsingAttributeAndSkaterIndex(rec, index) 82843A08: (rec.char, rec.id, the character of that skater). The
    // game gets the skater index coded as param = -100 - index (the audio side turns the character into a sentence mask:
    // the player is parameter 4 = 1, a pro his announcer id).
    runtime_.bind("ChallengeSpeech", "PlayNPCSpeechUsingAttributeAndSkaterIndex", [this, mission_speech, speech_info](Call& call) {
        host().request(make_request("ChallengeSpeech.PlayNPCSpeechUsingAttributeAndSkaterIndex", call));
        if (const auto info = speech_info(call.pointer(1))) mission_speech(info->first, info->second, -100 - call.integer(2, 0));
        return 0;
    });
    runtime_.bind("ChallengeSpeech", "PlayAnnouncerSpeech", [mission_speech, activity_int](Call& call) {
        mission_speech(activity_int("HostCharacter", 104), call.integer(1), call.integer(2, -1));
        return 0;
    });
    for (const char* name : {"BeginSimulPlay", "RegisterHUD", "SimulPlayPlayerComplete"}) forward("SimulPlay", name);

    // Challenge.GetGameMode 0x828401D0: sGameInfo.gameMode (Challenge.GameMode: SinglePlayer 1, PartyPlay 2, Tutorial 6 ...).
    // Without an answer from the game: SinglePlayer, the career.
    ask("Challenge", "GetGameMode", 1.f);
    // Skater counts. INFERRED default: the career human alone (the game answers with its real session).
    ask("Online", "GetNumOnlineSkaters", 1.f);
    ask("ChallengeManager", "GetNumHumanSkaters", 1.f);
    ask("SimulPlay", "GetBestSimulPlayScore", 0.f);
    ask("SimulPlay", "GetBestSimulPlayScoreOwner", std::monostate{});
    ask("SimulPlay", "IsBestSimulPlayScoreOwner", false);
    for (const char* name : {"SetManualsAreConnectors", "SetResetScoring", "DisableAllTrickTypes", "EnableTrickType", "ResetTrickTypeScoring", "SetPlayer", "SwitchCamera",
                             "SwitchChallengeCamera"})
        forward("ChallengeManager", name);
    // Teams.SetName(team, name) / GetName(team) -> string or nil.
    runtime_.bind("Teams", "SetName", [this](Call& call) {
        team_names_[call.integer(1)] = call.string(2);
        host().request(make_request("Teams.SetName", call)); // the game shows the names (the team standings box, the team result)
        return 0;
    });
    runtime_.bind("Teams", "GetName", [this](Call& call) {
        const auto it = team_names_.find(call.integer(1));
        return it == team_names_.end() ? call.push(std::monostate{}) : call.push(it->second);
    });
    // ChallengeStatus.GetHighScore(name) 0x827D0F98 -> the stored float, 0.0 when absent; SetHighScore(name, score) 0x827D1108.
    runtime_.bind("ChallengeStatus", "GetHighScore", [this](Call& call) {
        const auto it = high_scores.find(call.string(1));
        return call.push(it == high_scores.end() ? 0.f : it->second);
    });
    runtime_.bind("ChallengeStatus", "SetHighScore", [this](Call& call) {
        high_scores[call.string(1)] = call.number(2);
        host().request(make_request("ChallengeStatus.SetHighScore", call));
        return 0;
    });
    // Discovery.GetDiscoveryStatus(name) 0x828388E0 -> the int stored for the name, 0 when absent; SetDiscoveryStatus.
    runtime_.bind("Discovery", "GetDiscoveryStatus", [this](Call& call) {
        const auto it = discovery.find(call.string(1));
        return call.push(it == discovery.end() ? 0 : it->second);
    });
    runtime_.bind("Discovery", "SetDiscoveryStatus", [this](Call& call) {
        discovery[call.string(1)] = call.integer(2);
        host().request(make_request("Discovery.SetDiscoveryStatus", call));
        return 0;
    });
    forward("ChallengeSFX", "PlayChallengeSFX");
    forward("ChallengeMusic", "PlayMusic");
    // ChallengeMusic.UpdateLapRaceMusic(self, done, total, n): returns done / total (the music stages are the host's).
    runtime_.bind("ChallengeMusic", "UpdateLapRaceMusic", [this](Call& call) {
        host().request(make_request("ChallengeMusic.UpdateLapRaceMusic", call));
        const float total = call.number(3);
        return call.push(total != 0.f ? call.number(2) / total : 0.f);
    });
    for (const char* name : {"ActivateSpectatorWaypoint", "DeactivateSpectatorWaypoint", "ForceCullLivingWorld"}) forward("LivingWorld", name);
    for (const char* name : {"LoadLargeCrowd", "UnloadLargeCrowd"}) forward("Crowd", name);
    forward("ChallengeStatus", "ActivateChallenge");
    forward("Trigger", "ResetTriggerVolumeState");
    // The scenes of a challenge's FIRST sign-up (global data 96A46E5F831631C6: the career's first contest, every Own the Lot):
    // ActivityHasSignupPresentationEvents(self) 0x82856F70 (8255CAA8) until Discovery has them as SeenIntro (2);
    // AddSignupPresentationEventsToGroup(self, group) 0x82856FE0 (8255CB68) puts them into the group and marks them seen.
    const auto signup_scenes = [this](const Activity* activity, assets::ChallengeDb::Ref& owner) -> const assets::AttribValue* {
        if (!activity || !activity->records.global_data) return nullptr;
        const auto* events = runtime_.db().field(activity->records.global_data, std::uint64_t{0x96A46E5F831631C6ull}, &owner);
        return events && events->array && !events->array->items.empty() ? events : nullptr;
    };
    runtime_.bind("ChallengePresentation", "ActivityHasSignupPresentationEvents", [this, signup_scenes](Call& call) {
        assets::ChallengeDb::Ref owner;
        const auto* activity = call.activity(1);
        if (!signup_scenes(activity, owner)) return call.push(false);
        const auto known = discovery.find(signup_intro_name(activity->id));
        return call.push(known == discovery.end() || known->second != 2);
    });
    runtime_.bind("ChallengePresentation", "AddSignupPresentationEventsToGroup", [this, signup_scenes](Call& call) {
        assets::ChallengeDb::Ref owner;
        auto* activity = call.activity(1);
        auto* group = handle(call.pointer(2), kPresentation);
        const auto* events = signup_scenes(activity, owner);
        if (!group || !events) return 0;
        for (std::size_t i = 0; i < events->array->items.size() && group->events.size() < 16; ++i) {
            runtime_.push_attribute(owner, *events, static_cast<int>(i)); // (a pointer to the event, as the scripts pass those of an introduction)
            group->events.push_back(lua_touserdata(call.lua(), -1));
            lua_pop(call.lua(), 1);
        }
        const std::string name(signup_intro_name(activity->id));
        discovery[name] = 2;
        host().request(Request{"Discovery.SetDiscoveryStatus", {name, 2.f}, {}, activity});
        return 0;
    });
    // Localize.ConvertText(key, ...) -> the localised, formatted string (the game's string tables); without them: the key.
    for (const char* name : {"ConvertText", "ConvertTextNoHash"}) {
        const auto full = std::string("Localize.") + name;
        runtime_.bind("Localize", name, [this, full](Call& call) {
            const auto answer = host().query(make_request(full, call));
            return call.push(answer ? *answer : Value{call.string(1)});
        });
    }
    // Handles the scripts only pass back: the teleport sign-up HUD group and the minimap race icons.
    for (const auto& [module, name] : {std::pair{"HUD2", "SetupTeleportHUD"}, std::pair{"Map", "AddRaceGate"}, std::pair{"Map", "AddRaceCheckPoint"}, std::pair{"Map", "AddRaceFinish"}}) {
        const auto full = std::string(module) + "." + name;
        runtime_.bind(module, name, [this, full](Call& call) {
            auto request = make_request(full, call);
            const LightPointer made{make_handle(kHud, request.activity)};
            request.args.emplace_back(made); // (the last one: what the script will name it by)
            host().request(request);
            return call.push(made);
        });
    }
    // The rest of HUD2 and Callouts only tell the HUD what to show: forwarded as they are.
    for (const char* module : {"HUD2", "Callouts", "Map", "Icon"})
        for (const auto& name : runtime_.unbound(module)) forward(module, name);
    // cMsgEnterRealTime(port) 0x823B5268: message 0x7A98F6D1 to the presentation thread (the game leaves replay / NIS time).
    forward("_G", "cMsgEnterRealTime");
}

// ---------------------------------------------------------------------------- races, contests, 1-Up, S.K.A.T.E., HoM
void Managers::bind_modes() {
    const auto ask = [this](const char* module, const char* name, Value fallback) {
        const auto full = std::string(module) + "." + name;
        runtime_.bind(module, name, [this, full, fallback](Call& call) {
            const auto answer = host().query(make_request(full, call));
            return call.push(answer ? *answer : fallback);
        });
    };
    // ---- Race (cChallengeRaceManager): the per-racer records the scripts keep; update_race ranks them.
    // AddPlayerToRace(id, flag, team = -1) 0x82856330: the team is 1-based in Lua (the record's +32); an existing id is overwritten.
    runtime_.bind("Race", "AddPlayerToRace", [this](Call& call) {
        Racer racer;
        racer.id = call.integer(1);
        racer.flag = call.boolean(2);
        const int team = call.integer(3, -1);
        racer.team = team == -1 ? -1 : team - 1;
        racers_[racer.id] = racer;
        host().request(make_request("Race.AddPlayerToRace", call));
        return 0;
    });
    runtime_.bind("Race", "FinishPlayer", [this](Call& call) { // (id, time): finished, finish time; no message
        if (const auto it = racers_.find(call.integer(1)); it != racers_.end()) {
            it->second.finished = true;
            it->second.finish_time = call.number(2);
        }
        host().request(make_request("Race.FinishPlayer", call));
        return 0;
    });
    runtime_.bind("Race", "PlayerDisconnected", [this](Call& call) {
        if (const auto it = racers_.find(call.integer(1)); it != racers_.end()) it->second.disconnected = true;
        return 0;
    });
    runtime_.bind("Race", "RegisterPlayerTimer", [this](Call& call) {
        if (const auto it = racers_.find(call.integer(1)); it != racers_.end()) it->second.timer = call.integer(2);
        return 0;
    });
    runtime_.bind("Race", "SetPlayerProgress", [this](Call& call) { // (id, leg, gate) as retail passes them
        if (const auto it = racers_.find(call.integer(1)); it != racers_.end()) {
            it->second.leg = call.integer(2);
            it->second.gate = call.integer(3);
        }
        host().request(make_request("Race.SetPlayerProgress", call));
        return 0;
    });
    runtime_.bind("Race", "ResetRaceStats", [this](Call& call) { // sub_8255FD40: the racers and the stat block go
        racers_.clear();
        race_legs_.clear();
        race_active_ = false;
        host().request(make_request("Race.ResetRaceStats", call));
        return 0;
    });
    // StartRaceStats(startLocation, heat RefSpec, showKilledIt, indicator group) 0x82856708 -> StartRace 8255FDF0, AddGates 82560BC8: a leg
    // begins where the one before it ends, the first one at the start location.
    runtime_.bind("Race", "StartRaceStats", [this](Call& call) {
        race_active_ = true;
        race_legs_.clear();
        race_killed_time_.reset();
        const auto heat = call.refspec(2);
        const auto* activity = call.activity();
        if (const auto* mission = catalog_ && activity ? catalog_->find(activity->id) : nullptr; mission && heat) {
            missions::Point at{};
            if (const auto* start = catalog_->locator(*mission, runtime_.location_name(call.pointer(1)))) at = {start->matrix[12], start->matrix[13], start->matrix[14]};
            Ref owner;
            if (const auto* legs = runtime_.db().field(heat, assets::attrib_hash64("Legs"), &owner); legs && legs->array)
                for (const auto& leg : runtime_.db().follow_all(owner, *legs)) {
                    auto& points = race_legs_.emplace_back(1, at);
                    if (const auto* triggers = leg ? runtime_.db().field(leg, "SplitTimeTriggers") : nullptr; triggers && triggers->array)
                        for (const auto raw : triggers->array->items) { // (a tTriggerID: the volume's id at +8)
                            const std::uint64_t id = std::uint64_t{be32(raw, 8)} << 32 | be32(raw, 12);
                            const auto volume = std::find_if(mission->volumes.begin(), mission->volumes.end(), [&](const auto& v) { return v.id == id; });
                            points.push_back(volume != mission->volumes.end() ? volume->center : points.back());
                        }
                    at = points.back();
                }
            if (const auto* time = runtime_.db().field(heat, "KilledItTime"); time && call.boolean(3)) race_killed_time_ = time->as_float();
        }
        host().request(make_request("Race.StartRaceStats", call));
        return 0;
    });
    runtime_.bind("Race", "StopRaceStats", [this](Call& call) {
        race_active_ = false;
        host().request(make_request("Race.StopRaceStats", call));
        return 0;
    });
    runtime_.bind("Race", "IsInRace", [this](Call& call) { return call.push(race_active_); });
    runtime_.bind("Race", "GetRank", [this](Call& call) {
        const auto it = racers_.find(call.integer(1));
        return call.push(it == racers_.end() ? -1 : it->second.rank);
    });
    runtime_.bind("Race", "GetEstimatedTimeToFinish", [this](Call& call) {
        const auto it = racers_.find(call.integer(1));
        return call.push(it == racers_.end() ? 0.f : it->second.estimated);
    });

    // ---- Random 0x828479F0 / 0x82847AB8: trunc(lo + RandValue * (hi - lo) * 2.3283064e-10), an integer in 1..n / lo..hi.
    // RandValue is the simulation's generator (Sk8::Random, an add-with-carry generator whose seed is the game's): the game
    // supplies it through the query "Random.Value" (a number 0 .. 2^32 - 1); else a PROVISIONAL xorshift.
    const auto rand_value = [this]() -> float {
        if (const auto answer = host().query(Request{"Random.Value", {}, {}, nullptr}); answer && std::holds_alternative<float>(*answer)) return std::get<float>(*answer);
        random_state_ ^= random_state_ << 13;
        random_state_ ^= random_state_ >> 17;
        random_state_ ^= random_state_ << 5;
        return static_cast<float>(random_state_);
    };
    const auto random_in = [rand_value](float lo, float hi) {
        const float value = rand_value() * (hi - lo) * 2.3283064e-10f + lo;
        // The float product can reach `hi` at the very top of an ascending range. A descending range (retail data has them:
        // SoloRunAIScoreMin 3500 / Max 2000 of street_univ_01) runs down from `lo` in TU3's formula and needs no clamp
        // (the clamp made every solo AI score exactly Max).
        return static_cast<int>(lo < hi && value >= hi ? hi - 1.f : value);
    };
    runtime_.bind("Random", "GetRandomNumber", [random_in](Call& call) { return call.push(random_in(1.f, static_cast<float>(call.integer(1) + 1))); });
    runtime_.bind("Random", "GetRandomNumberRange", [random_in](Call& call) {
        return call.push(random_in(static_cast<float>(call.integer(1)), static_cast<float>(call.integer(2) + 1)));
    });

    // ---- AI (ChallengeAIManager): what the scripts ask of the competitors.
    runtime_.bind("AI", "LoadRaceHeatPaths", [](Call& call) { return call.push(0); }); // the same stub as LoadPaths
    ask("AI", "GetPathCount", 0.f);
    ask("AI", "FollowTrickPattern", false);
    ask("AI", "GetCharacterPercentageWillDoABDTrick", 0.f);
    ask("AI", "GetIfSkaterIsRegularStance", true);
    runtime_.bind("AI", "SkaterDistanceFromLocation", [this](Call& call) { // 0x8284BAF8: metres to the locator's own position
        const auto answer = host().query(place_request("AI.SkaterDistanceFromLocation", call));
        return call.push(answer ? *answer : Value{0.f});
    });
    for (const char* name : {"SetScoreBiasMultiplier", "FilterPaths", "StartLapPaths", "ClearBehavior", "SetAIRespawnBehaviour"}) forward("AI", name);
    runtime_.bind("AI", "ClearTeleports", [this](Call& call) { // 82D55E88: who still waits is not moved, and a running transition is over
        host().request(make_request("AI.ClearTeleports", call));
        transition_.waiting.clear();
        if (transition_.running) {
            reset_effect(FadeOut);
            reset_effect(FadeIn);
            runtime_.post(Message{hash32("cMsgTeleportTransitionFinished"), {}});
        }
        transition_ = {};
        return 0;
    });

    // ---- contests, replay, DMO operations
    forward("DMO", "RunDMOOperations");
    forward("ChallengeReplay", "ResetReplayBuffer");
    forward("SequenceConnector", "SetContestRound");

    // ---- Trick (the scoring module's state for a player): the game answers; without it "nothing" (false / 0 / nil).
    for (const char* name : {"IsSkaterInAir", "IsInSequence", "IsWipingOut", "IsInAirWithValidLaunchTrick", "IsDoingTrick"}) ask("Trick", name, false);
    for (const char* name : {"GetNumTrickType", "GetCompletedAirDegreesOfSpin", "GetCompletedAir180Count", "GetCompletedAirNumFlips", "GetCompletedAirHeight",
                             "GetCompletedAirTime", "GetCompletedAirGrabTime", "GetCompletedAirHorizontalDistance", "GetCompletedGrindDistance", "GetCompletedSequenceGrindDistance",
                             "GetCompletedSequenceScore", "GetHOMScore", "GetTrickTypeFromScorableID"})
        ask("Trick", name, 0.f);
    ask("Trick", "GetTrickIndexFromScorableID", -1.f);
    ask("Trick", "GetTrickName", std::monostate{});

    // ---- S.K.A.T.E.
    ask("Skate", "MatchedPattern", false);
    ask("Skate", "AddTrickToAlreadyBeenDoneList", false);
    for (const char* name : {"ResetSkateTrackers", "StartSkatePath", "UpdateAttemptItem", "ResetAttemptItem", "ResetSetItem", "ChallengeCompleted"}) forward("Skate", name);

    // ---- Hall of Meat
    ask("HOM", "GetHOMScore", 0.f);
    ask("HOM", "GetHOMStartFrame", 0.f);
    ask("HOM", "IsHOMReadyToStartReplay", false);
    ask("Entity", "GetSpeed", -1.f); // -1 when the skater does not exist
    ask("Time", "GetVisualGameTick", 0.f);

    // ---- the rest
    // GameMode: every member is one of the two debug stubs (0x82839358 false; the ratio 1.0 is bound in offline_natives).
    for (const auto& name : runtime_.unbound("GameMode")) runtime_.bind("GameMode", name, [](Call& call) { return call.push(false); });
    ask("ChallengeManager", "GetSkaterCount", 1.f);
    ask("Progression", "GetTeamName", std::monostate{}); // the team name of the save, nil without one
    // OTL.GetOTLChallengeParent(child) 0x82857190: the `self` of the Own the Lot challenge whose OnlineFreeSkateActivities holds
    // the child (the activity scripts read .Name and the activity list from it). The parent is the child's global-data field
    // 9233A3E52805D3FC (a ClassRefSpec to its `challenges` record); nil when the record has none.
    runtime_.bind("OTL", "GetOTLChallengeParent", [this](Call& call) {
        // The scripts pass self.Name (a string).
        auto* child = call.count() >= 1 && !call.is_nil(1) ? runtime_.activity(call.string(1)) : call.activity();
        if (!child || !child->records.global_data) return call.push(std::monostate{});
        const auto* parent = runtime_.db().field(child->records.global_data, std::uint64_t{0x9233A3E52805D3FCull});
        if (!parent || parent->array || parent->raw.size() < 16) return call.push(std::monostate{});
        // A ClassRefSpec (16 bytes) holds the key first; a RefSpec (24 bytes) holds it after the class.
        const std::size_t at = parent->raw.size() >= 24 ? 8 : 0;
        const std::uint64_t key = std::uint64_t(be32(parent->raw, at)) << 32 | be32(parent->raw, at + 4);
        // The key is the hash of the parent's record name; the names come from the banks' own record list.
        static std::map<std::uint64_t, std::string> names;
        if (names.empty())
            for (const auto& id : challenge_ids(runtime_.db())) names.emplace(assets::attrib_hash64(id), id);
        const auto name = names.find(key);
        if (name == names.end()) return call.push(std::monostate{});
        auto* lot = runtime_.activity(name->second);
        return lot ? call.push_self(*lot) : call.push(std::monostate{});
    });
    for (const char* name : {"SetTeam", "SwitchCamera", "LeaveGame", "UnpauseSim", "SetLeaderboardScore", "SetLeaderboardTime"}) forward("Online", name);
    forward("Transition", "EndTransition");
    // ChallengeAsset.LoadAdditionalChallengeHull / Unload: asynchronous; cMsgAdditionalHullLoadComplete / UnLoadComplete
    // {ActivityKey} is queued when done (here: at the call, there being nothing to load without the game).
    for (const auto& [name, message] : {std::pair{"LoadAdditionalChallengeHull", "cMsgAdditionalHullLoadComplete"}, std::pair{"UnloadAdditionalChallengeHull", "cMsgAdditionalHullUnLoadComplete"}}) {
        const auto full = std::string("ChallengeAsset.") + name;
        const auto id = hash32(message);
        runtime_.bind("ChallengeAsset", name, [this, full, id](Call& call) {
            auto request = make_request(full, call);
            host().request(request);
            const float key = request.activity ? static_cast<float>(request.activity->graph.id) : 0.f;
            runtime_.post(Message{id, {{"ActivityKey", key}}});
            return 0;
        });
    }
    for (const char* name : {"NotifyChallengeCompleteForObjectives", "SendPlayerRoundResult", "SendPlayerOverallResult", "SetIsGotoSignupAvailable"}) forward("Challenge", name);
    for (const auto& name : runtime_.unbound("DMO")) forward("DMO", name); // prop operations of the challenge (cChallengeDMOManager)
    // Presentation-only modules: whatever is still unbound is forwarded as it is.
    for (const char* module : {"ChallengeSpeech", "FrontEnd", "VisualIndicators", "Results", "Callouts", "Crowds", "Crowd", "ChallengeMusic", "ChallengeSFX"})
        for (const auto& name : runtime_.unbound(module)) forward(module, name);
}

} // namespace skate3::challenge
