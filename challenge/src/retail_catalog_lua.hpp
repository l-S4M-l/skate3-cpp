// SPDX-License-Identifier: GPL-3.0-only
// Static reading of the retail progression handlers' Lua 5.1 bytecode (private to retail_catalog.cpp): the chunk decoder and
// the literal-call index tools/mission_data/export.py (class Lua51) and tools/mission_data/lua_literals.py build offline, and
// prepare_district.py's branch_split. Nothing is executed.
//
// RECOVERED chunk format (every retail chunk, missions/lua_chunk.hpp): header 1B 4C 75 61 51 00 01 04 04 04 04 00 = Lua 5.1,
// little endian, int 4, size_t 4, Instruction 4, lua_Number 4 (float). Instruction fields (lopcodes.h): op = bits 0..5,
// A = bits 6..13, C = bits 14..22, B = bits 23..31, Bx = bits 14..31, sBx = Bx - 131071.
#pragma once
#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace skate3::challenge::lua_static {

// What a register or argument is known to hold (lua_literals.calls: constants and global / table-member symbols; anything
// else is unknown).
struct Value {
    enum Kind { unknown, nil, boolean, number, string, symbol, call_result } kind = unknown;
    bool flag = false;
    double number_value = 0.0;
    std::string text; // string constant, symbol ("Module.Function") or the called symbol of a call result
    bool is_string() const { return kind == string; }
};
// One CALL whose function is a known symbol.
struct Call {
    std::string name;        // "ChangeState", "ChallengeStatus.ActivateChallenge"
    std::vector<Value> args; // the fixed arguments (B - 1 of them; none when B is 0)
    std::uint32_t pc = 0;
    std::string prototype;   // "root" = the chunk's main function, "root/0" = its first closure (the handler h_<key>) ...
    bool has_control_flow = false; // its prototype has a JMP / EQ / LT / LE / TEST / TESTSET / FORLOOP / TFORLOOP
};
struct Handler {
    std::vector<Call> calls; // every prototype's, depth first in prototype order
    // prepare_district.py branch_split: the PCs of the handler function (prototype root/0, or root when the chunk has no
    // closure) that sit inside forward if / else blocks; nullopt when it loops or jumps backwards.
    std::optional<std::set<std::uint32_t>> branch;
    bool any_control_flow() const;
    std::vector<const Call*> straight() const;    // calls outside the handler function's branches
    std::vector<const Call*> conditional() const; // calls of root/0 inside them
};
// Throws std::runtime_error("Lua chunk: ...") for anything that is not a complete Lua 5.1 chunk.
Handler analyse(std::span<const std::uint8_t> chunk);

} // namespace skate3::challenge::lua_static
