// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/challenge/graph_data.hpp"
#include <set>

namespace skate3::challenge {
namespace {
using Ref = assets::ChallengeDb::Ref;

std::string text_of(const assets::ChallengeDb& db, const Ref& ref, std::string_view field) {
    const auto* value = db.field(ref, field);
    return value && value->is_text() && !value->array ? value->text() : std::string();
}
// The collections a reference array names. Challenge graphs store Attrib::RefSpec elements (24 bytes: class, key, extra);
// the progression classes store Attrib::Gen::ClassRefSpec_<class> elements (16 bytes: the collection key first, the class
// fixed by the type), resolved in the record's own vault, then the always-loaded banks.
std::vector<Ref> follow_list(const assets::ChallengeDb& db, const Ref& owner, const assets::AttribValue& value, std::string_view class_name) {
    if (!value.array || value.array->stride >= 24) return db.follow_all(owner, value);
    std::vector<Ref> out;
    const auto class_key = assets::attrib_hash64(class_name);
    for (const auto& item : value.array->items) {
        std::uint8_t spec[24]{};
        for (int i = 0; i < 8; ++i) {
            spec[i] = static_cast<std::uint8_t>(class_key >> (56 - 8 * i));
            spec[8 + i] = i < static_cast<int>(item.size()) ? item[static_cast<std::size_t>(i)] : std::uint8_t{0};
        }
        out.push_back(db.follow(owner, spec, value.heap));
    }
    return out;
}
Ref follow_field(const assets::ChallengeDb& db, const Ref& ref, std::uint64_t field) {
    const auto* value = db.field(ref, field);
    if (!value || value->array) return {};
    return db.follow(ref, value->raw, value->heap);
}
} // namespace

std::vector<std::string> challenge_banks(const assets::ChallengeDb& db) {
    std::vector<std::string> out{std::string(kMainBank)};
    const auto class_key = assets::attrib_hash64("challenges");
    for (const auto& info : db.vaults()) {
        if (info.package.empty() || info.path == kMainBank) continue;
        if (info.path.find("/challenge_local_data/") != std::string::npos || info.path.find("/challenge_stategraph/") != std::string::npos ||
            info.path.find("/progressionbanks/") != std::string::npos)
            continue;
        const auto* vault = db.vault(info.path);
        if (!vault) continue;
        for (const auto& collection : vault->collections())
            if (collection.class_key == class_key) {
                out.push_back(info.path);
                break;
            }
    }
    return out;
}

std::optional<ChallengeRecords> find_challenge(const assets::ChallengeDb& db, std::string_view id) {
    ChallengeRecords out;
    for (const auto& bank : challenge_banks(db)) {
        out.definition = db.find(bank, "challenges", id);
        if (out.definition) break;
    }
    if (!out.definition) return std::nullopt;
    out.id = std::string(id);
    out.global_data = follow_field(db, out.definition, assets::attrib_hash64("GlobalData"));
    out.local_data = follow_field(db, out.definition, kFieldLocalData);
    out.graph = follow_field(db, out.definition, assets::attrib_hash64("StateGraph"));
    return out;
}

std::vector<std::string> challenge_ids(const assets::ChallengeDb& db) {
    std::vector<std::string> out;
    std::set<std::string> seen;
    const auto class_key = assets::attrib_hash64("challenges");
    const auto name_key = assets::attrib_hash64("Name");
    for (const auto& path : challenge_banks(db)) {
        const auto* bank = db.vault(path);
        if (!bank) continue;
        for (const auto& collection : bank->collections()) {
            if (collection.class_key != class_key) continue;
            // a pack's bank carries copies of its parents (templates the main bank already listed)
            if (const auto* name = collection.own(name_key); name && name->is_text() && !name->array)
                if (auto text = name->text(); seen.insert(text).second) out.push_back(std::move(text));
        }
    }
    return out;
}

missions::GraphDef load_graph(const assets::ChallengeDb& db, const Ref& graph, std::vector<std::string>* problems) {
    missions::GraphDef out;
    if (!graph) return out;
    const auto note = [&](std::string text) {
        if (problems) problems->push_back(std::move(text));
    };
    out.key = graph.collection->key;
    out.vault = graph.vault;
    out.name = text_of(db, graph, "Name");
    Ref states_owner;
    const auto* states = db.field(graph, kFieldGraphStates, &states_owner);
    if (!states) return out;
    const bool world_script = graph.collection->class_key == assets::attrib_hash64("worldscripting_stategraph");
    const bool progression = world_script || graph.collection->class_key == assets::attrib_hash64("progression_stategraph");
    for (const auto& state_ref : follow_list(db, states_owner, *states, world_script ? "worldscripting_state" : "progression_state")) {
        if (!state_ref) {
            note(out.name + ": a state reference does not resolve");
            continue;
        }
        missions::StateDef state;
        state.key = state_ref.collection->key;
        state.name = text_of(db, state_ref, "Name");
        Ref handlers_owner;
        if (const auto* handlers = db.field(state_ref, progression ? kFieldProgressionStateHandlers : kFieldStateHandlers, &handlers_owner)) {
            for (const auto& handler_ref : follow_list(db, handlers_owner, *handlers, world_script ? "worldscripting_handler" : "progression_handler")) {
                if (!handler_ref) {
                    note(out.name + "/" + state.name + ": a handler reference does not resolve");
                    continue;
                }
                missions::HandlerDef handler;
                handler.key = handler_ref.collection->key;
                handler.message = text_of(db, handler_ref, "Name");
                if (const auto* id = db.field(handler_ref, kFieldHandlerMessageId); id && !id->array) handler.message_id = id->as_u32();
                if (const auto* chunk = db.field(handler_ref, kFieldHandlerChunk); chunk && !chunk->array) handler.chunk = assets::ChallengeDb::blob(*chunk);
                if (handler.chunk.empty()) note(out.name + "/" + state.name + "/" + handler.message + ": no Lua chunk");
                state.handlers.push_back(std::move(handler));
            }
        }
        out.states.push_back(std::move(state));
    }
    return out;
}

} // namespace skate3::challenge
