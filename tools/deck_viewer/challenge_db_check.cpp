// SPDX-License-Identifier: GPL-3.0-only
// Console check of the run-time challenge database (assets/challenge_db.hpp) and of the retail Lua loading
// (missions/lua_chunk.hpp, state_graph.hpp) over the user's own game data. No file is written.
//
//   skate3_challenge_db_check <game data folder (with big/db.big)> [<dlc root> | --no-dlc] [--list] [--challenge <id>]
//
// Exit 0 when every vault parses, every retail Lua chunk loads in the port's Lua and every handler chunk defines the
// global its key names; else 1. ctest `challenge_db_retail`.
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/graph_data.hpp"
#include "skate3/missions/lua_chunk.hpp"
#include "skate3/missions/state_graph.hpp"
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace skate3;

int main(int argc, char** argv) try {
    if (argc < 2) {
        std::cerr << "usage: skate3_challenge_db_check <game data folder> [<dlc root> | --no-dlc] [--list]\n";
        return 2;
    }
    const std::filesystem::path data = argv[1];
    bool list = false, no_dlc = false;
    std::filesystem::path dlc_root;
    std::string show;
    std::vector<std::string> fields;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--list") list = true;
        else if (arg == "--challenge" && i + 1 < argc) show = argv[++i];
        else if (arg == "--field" && i + 1 < argc) fields.push_back(argv[++i]); // with --challenge: where each record gets the field
        else if (arg == "--no-dlc") no_dlc = true;
        else dlc_root = arg;
    }
    std::vector<std::filesystem::path> packs;
    if (!no_dlc) packs = dlc_root.empty() ? assets::find_dlc_bigs() : assets::dlc_bigs_in(dlc_root);
    const assets::ChallengeDb db(data / "big" / "db.big", packs);

    const auto blob_type = assets::attrib_hash64("Attrib::Blob");
    const auto compiled_type = assets::attrib_hash64("LuaState::tCompiledLua");
    const auto objective_type = assets::attrib_hash64("Sk8::Challenge::tObjectiveDefinition");
    const auto handler_class = assets::attrib_hash64("challenge_messagehandlers");

    missions::ChallengeLua lua;
    std::size_t vaults = 0, bad_vaults = 0, collections = 0, chunks = 0, bad_chunks = 0, sources = 0, bad_sources = 0, handlers = 0, bad_handlers = 0;
    std::map<std::string, std::size_t> by_package, classes, signatures;
    std::set<std::string> messages;
    std::vector<std::string> problems;
    const auto problem = [&](std::string text) {
        if (problems.size() < 40) problems.push_back(std::move(text));
    };
    for (const auto& info : db.vaults()) {
        ++vaults;
        ++by_package[info.package.empty() ? "base" : info.package];
        const auto* vault = db.vault(info.path);
        if (!vault) {
            ++bad_vaults;
            problem("vault does not parse: " + info.path);
            continue;
        }
        for (const auto& collection : vault->collections()) {
            ++collections;
            ++classes[vault->name(collection.class_key)];
            const bool is_handler = collection.class_key == handler_class;
            bool handler_chunk = false;
            for (const auto& value : collection.values) {
                const auto each = [&](std::span<const std::uint8_t> raw) {
                    if (value.type == blob_type) {
                        const auto bytes = assets::ChallengeDb::blob(raw, value.heap);
                        if (bytes.size() < 4 || bytes[0] != 0x1B || bytes[1] != 'L' || bytes[2] != 'u' || bytes[3] != 'a') return;
                        ++chunks;
                        const auto label = info.path + "/" + vault->name(collection.key);
                        if (const auto error = lua.check_retail_chunk(bytes, label); !error.empty()) {
                            ++bad_chunks;
                            problem("chunk " + label + ": " + error);
                            return;
                        }
                        const auto shape = missions::chunk_info(bytes);
                        std::string signature = std::to_string(shape.parameters) + "(";
                        for (std::size_t i = 0; i < shape.parameter_names.size(); ++i) signature += (i ? ", " : "") + shape.parameter_names[i];
                        ++signatures[signature + ")"];
                        if (is_handler) {
                            handler_chunk = true;
                            char expected[32];
                            std::snprintf(expected, sizeof expected, "h_%016llX", static_cast<unsigned long long>(collection.key));
                            if (shape.global != expected) {
                                ++bad_handlers;
                                problem("handler " + label + " defines '" + shape.global + "', expected " + expected);
                            }
                        }
                    } else if (value.type == compiled_type || value.type == objective_type) {
                        if (raw.size() < 4) return;
                        const auto pointer = std::uint32_t(raw[0]) << 24 | std::uint32_t(raw[1]) << 16 | std::uint32_t(raw[2]) << 8 | raw[3];
                        if (!pointer) return;
                        const auto source = value.heap_string(pointer);
                        if (source.empty()) return;
                        ++sources;
                        const auto label = info.path + "/" + vault->name(collection.key);
                        if (const auto error = lua.check_source(source, label); !error.empty()) {
                            // Two retail objective sources do not compile in stock Lua 5.1 either (RECOVERED from the user's db.big:
                            // tut_sksc_03 line 11 "')' expected near 'then'", hom_indu_05_0 line 4 "'end' expected").
                            const bool known = label.ends_with("/tut_sksc_03") || label.ends_with("/hom_indu_05_0");
                            if (!known) ++bad_sources;
                            problem(std::string(known ? "(known retail error) " : "") + "source " + label + ": " + error);
                        }
                    }
                };
                if (value.array) for (const auto& item : value.array->items) each(item);
                else each(value.raw);
            }
            if (is_handler) {
                ++handlers;
                if (!handler_chunk) {
                    // a handler without bytecode (a parent / template record) is not an error
                } else if (const auto* name = db.field({vault, &collection, info.path}, "Name")) {
                    messages.insert(name->text());
                }
            }
        }
    }
    std::cout << "CHALLENGE_DB vaults=" << vaults << " unparsed=" << bad_vaults << " collections=" << collections << " packages:";
    for (const auto& [package, count] : by_package) std::cout << ' ' << package << '=' << count;
    std::cout << "\nCHALLENGE_DB lua chunks=" << chunks << " failed=" << bad_chunks << " sources=" << sources << " unexpected failures=" << bad_sources
              << " handler records=" << handlers << " wrong global=" << bad_handlers << " distinct messages=" << messages.size() << '\n';
    for (const auto& [signature, count] : signatures) std::cout << "CHALLENGE_DB signature " << count << " x " << signature << '\n';
    if (list) {
        for (const auto& [name, count] : classes) std::cout << "CHALLENGE_DB class " << name << ' ' << count << '\n';
        std::cout << "CHALLENGE_DB messages:";
        for (const auto& message : messages) std::cout << ' ' << message;
        std::cout << '\n';
    }
    // Every challenge definition: its records and its state graph; each graph's handlers are run once (their top level
    // only defines h_<key>) in one Lua state, as TU3 keeps them.
    std::size_t challenges = 0, with_graph = 0, without_local = 0, graph_problems = 0, defined = 0;
    std::map<std::string, std::size_t> graph_use;
    std::map<std::string, missions::GraphDef> graphs;
    for (const auto& id : challenge::challenge_ids(db)) {
        ++challenges;
        const auto records = challenge::find_challenge(db, id);
        if (!records) continue;
        if (!records->local_data) ++without_local;
        if (!records->graph) continue;
        ++with_graph;
        const auto key = records->graph.vault + "#" + std::to_string(records->graph.collection->key);
        if (!graphs.contains(key)) {
            std::vector<std::string> notes;
            auto graph = challenge::load_graph(db, records->graph, &notes);
            graph_problems += notes.size();
            for (auto& note : notes) problem("graph " + note);
            for (const auto& state : graph.states)
                for (const auto& handler : state.handlers) {
                    if (handler.chunk.empty()) continue;
                    char global[32];
                    std::snprintf(global, sizeof global, "h_%016llX", static_cast<unsigned long long>(handler.key));
                    try {
                        lua.run_retail_chunk(handler.chunk, graph.name + "/" + state.name + "/" + handler.message);
                        if (lua.has_global_function(global)) ++defined;
                        else { ++graph_problems; problem("handler " + graph.name + "/" + state.name + "/" + handler.message + " did not define " + global); }
                    } catch (const std::exception& error) {
                        ++graph_problems;
                        problem(error.what());
                    }
                }
            graphs.emplace(key, std::move(graph));
        }
        ++graph_use[graphs.at(key).name];
        if (id == show) {
            const auto& graph = graphs.at(key);
            std::cout << "CHALLENGE " << id << " definition=" << records->definition.vault << " global=" << (records->global_data ? records->global_data.vault : "-")
                      << " local=" << (records->local_data ? records->local_data.vault : "-") << " graph=" << graph.name << " (" << graph.vault << ")\n";
            for (const auto& field : fields) {
                const auto field_key = skate3::assets::attrib_hash64(field);
                const std::pair<const char*, const skate3::assets::ChallengeDb::Ref*> parts[] = {{"definition", &records->definition}, {"global", &records->global_data}, {"local", &records->local_data}};
                for (const auto& [label, ref] : parts) {
                    if (!*ref) continue;
                    std::cout << "  field " << field << " in " << label << " (" << ref->vault << ", parent " << std::hex << ref->collection->parent << std::dec << "): ";
                    skate3::assets::ChallengeDb::Ref owner;
                    if (const auto* value = db.field(*ref, field_key, &owner)) {
                        std::cout << "from " << owner.vault << " key " << std::hex << owner.collection->key << " raw";
                        for (const auto b : value->raw) std::cout << ' ' << static_cast<int>(b);
                        std::cout << std::dec << (value->array ? " (array)" : "") << '\n';
                    } else std::cout << "none\n";
                }
            }
            for (const auto& state : graph.states) {
                std::cout << "  state " << state.name << ':';
                for (const auto& handler : state.handlers) std::cout << ' ' << handler.message;
                std::cout << '\n';
            }
        }
    }
    // The progression state graphs (the career: actions' graphs in data/db/progressionbanks/main and each pack's bank): the
    // same record shape on the progression_* classes.
    {
        std::size_t progression_graphs = 0, progression_states = 0, progression_handlers = 0, actions = 0;
        const auto graph_class = assets::attrib_hash64("progression_stategraph"), action_class = assets::attrib_hash64("progression_action");
        for (const auto& info : db.vaults()) {
            if (info.path.find("/progressionbanks/") == std::string::npos) continue;
            const auto* vault = db.vault(info.path);
            if (!vault) continue;
            for (const auto& collection : vault->collections()) {
                if (collection.class_key == action_class) ++actions;
                if (collection.class_key != graph_class) continue;
                std::vector<std::string> notes;
                const auto graph = challenge::load_graph(db, assets::ChallengeDb::Ref{vault, &collection, info.path}, &notes);
                if (graph.states.empty()) continue; // a parent record
                ++progression_graphs;
                graph_problems += notes.size();
                for (auto& note : notes) problem("progression graph " + note);
                for (const auto& state : graph.states) {
                    ++progression_states;
                    for (const auto& handler : state.handlers) {
                        if (handler.chunk.empty()) continue;
                        try {
                            lua.run_retail_chunk(handler.chunk, graph.name + "/" + state.name + "/" + handler.message);
                            ++progression_handlers;
                        } catch (const std::exception& error) {
                            ++graph_problems;
                            problem(error.what());
                        }
                    }
                }
                if (graph.name == show) {
                    std::cout << "PROGRESSION " << graph.name << " (" << info.path << ")\n";
                    for (const auto& state : graph.states) {
                        std::cout << "  state " << state.name << ':';
                        for (const auto& handler : state.handlers) std::cout << ' ' << handler.message;
                        std::cout << '\n';
                    }
                }
            }
        }
        std::cout << "CHALLENGE_DB progression graphs=" << progression_graphs << " states=" << progression_states << " handlers=" << progression_handlers
                  << " actions=" << actions << '\n';
    }
    std::cout << "CHALLENGE_DB challenges=" << challenges << " with a state graph=" << with_graph << " without local data=" << without_local
              << " distinct graphs=" << graphs.size() << " handlers defined=" << defined << " graph problems=" << graph_problems << '\n';
    if (list)
        for (const auto& [name, count] : graph_use) std::cout << "CHALLENGE_DB graph " << name << " used by " << count << '\n';
    if (list) { // every attribute type the challenge vaults use, with its size and how many fields have it
        std::map<std::string, std::pair<std::size_t, std::size_t>> types;
        std::set<std::uint64_t> seen_classes;
        for (const auto& info : db.vaults()) {
            const auto* vault = db.vault(info.path);
            if (!vault) continue;
            for (const auto& collection : vault->collections()) {
                if (!seen_classes.insert(collection.class_key).second) continue;
                if (const auto* cls = vault->find_class(collection.class_key))
                    for (const auto& field : cls->fields) {
                        auto& entry = types[vault->name(field.type)];
                        entry.first = field.size;
                        ++entry.second;
                    }
            }
        }
        for (const auto& [name, entry] : types) std::cout << "CHALLENGE_DB type " << name << " size=" << entry.first << " fields=" << entry.second << '\n';
    }
    if (list) { // where each DLC pack keeps its vaults, and which of them hold `challenges` records
        std::map<std::string, std::size_t> folders;
        const auto challenges_class = assets::attrib_hash64("challenges");
        for (const auto& info : db.vaults()) {
            if (info.package.empty()) continue;
            const auto slash = info.path.find_last_of('/');
            ++folders[info.package + " " + info.path.substr(0, slash)];
            std::size_t records = 0;
            if (const auto* vault = db.vault(info.path))
                for (const auto& collection : vault->collections()) records += collection.class_key == challenges_class;
            if (records) std::cout << "CHALLENGE_DB dlc challenges " << info.package << ' ' << info.path << " records=" << records << '\n';
        }
        for (const auto& [folder, count] : folders) std::cout << "CHALLENGE_DB dlc vaults " << folder << " x " << count << '\n';
    }
    for (const auto& text : problems) std::cout << "CHALLENGE_DB PROBLEM " << text << '\n';
    return bad_vaults || bad_chunks || bad_sources || bad_handlers || graph_problems ? 1 : 0;
} catch (const std::exception& error) {
    std::cerr << "CHALLENGE_DB error: " << error.what() << '\n';
    return 1;
}
