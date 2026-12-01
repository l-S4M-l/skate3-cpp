// SPDX-License-Identifier: GPL-3.0-only
// The retail challenge state graphs, run as TU3 runs them (research/CAREER_STORY.md sections 3-4).
//
// A graph (db.big challenge_stategraph) is a list of states (challenge_states); a state is a list of message handlers
// (challenge_messagehandlers); a handler is a Lua 5.1 chunk defining `function h_<handler key>(self, message, vars,
// sharedvars, globalvars)`. This header holds the data model and the Lua state that loads those chunks. The data comes
// from assets::ChallengeDb at run time (the game's own db.big / DLC packs); nothing here reads a converted file.
#pragma once
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace skate3::missions {

struct HandlerDef {
    std::uint64_t key{};        // the collection key: the chunk's global is h_%016llX of it (ExecuteScriptedHandler 0x82D06DF8)
    std::string message;        // challenge_messagehandlers.Name, e.g. "stateenter", "timerexpired"
    std::uint32_t message_id{}; // field 6931057318D2132E (stateenter = 0xF0D714B1)
    std::span<const std::uint8_t> chunk; // the retail Lua chunk (points into the vault; valid while the ChallengeDb lives)
};
struct StateDef {
    std::uint64_t key{};
    std::string name;           // "initial", "challenge_running", "global", ...
    std::vector<HandlerDef> handlers;
};
struct GraphDef {
    std::uint64_t key{};
    std::string name, vault;    // "objectives_shared", "data/db/challenge_stategraph/objectives_shared"
    std::vector<StateDef> states;
    const StateDef* state(std::string_view name) const;
};

// One Lua state built like TU3's (float lua_Number; base, string, table, math libraries), able to load retail chunks.
class ChallengeLua {
public:
    ChallengeLua();
    ~ChallengeLua();
    ChallengeLua(const ChallengeLua&) = delete;
    ChallengeLua& operator=(const ChallengeLua&) = delete;
    lua_State* state() const { return state_; }
    // Loads a retail chunk (re-emitted for the host by host_chunk) and runs its top level, which defines the handler's
    // global. `name` is the chunk name in error messages. Throws std::runtime_error with Lua's message.
    void run_retail_chunk(std::span<const std::uint8_t> retail, std::string_view name);
    // Compiles (does not run) a retail chunk / a Lua source string; "" on success, else Lua's message. For data checks.
    std::string check_retail_chunk(std::span<const std::uint8_t> retail, std::string_view name);
    std::string check_source(std::string_view source, std::string_view name);
    bool has_global_function(std::string_view name) const;

private:
    lua_State* state_{};
};

} // namespace skate3::missions
