// SPDX-License-Identifier: GPL-3.0-only
// Retail Lua chunks (the Attrib::Blob payloads of db.big's challenge_messagehandlers / progression handlers).
//
// RECOVERED (every one of the 965 retail chunks): header 1B 4C 75 61 51 00 01 04 04 04 04 00 = Lua 5.1, official
// format, little endian, sizeof(int) 4, sizeof(size_t) 4, sizeof(Instruction) 4, sizeof(lua_Number) 4, not integral.
// The port's Lua is built with the same float lua_Number (missions/CMakeLists.txt); the only field that differs on the
// x64 host is size_t (8), which the chunk format uses for string lengths only. `host_chunk` re-emits a retail chunk with
// that width; no instruction, constant or debug record changes.
#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace skate3::missions {

// The retail chunk as the host's luaU_undump accepts it. Throws std::runtime_error("Lua chunk: ...") for anything that is
// not a complete retail-format chunk (the whole input must be consumed).
std::vector<std::uint8_t> host_chunk(std::span<const std::uint8_t> retail);

// What a chunk defines, without running it: the retail handler chunks have one top-level statement,
// `function h_<16 hex>(self, message, vars, sharedvars, globalvars) ... end` (RECOVERED from the debug records).
struct ChunkInfo {
    std::string global;                  // the SETGLOBAL name of the top-level closure ("" when the chunk is not of that shape)
    std::uint8_t parameters{};           // of that closure
    std::vector<std::string> parameter_names; // from its local-variable debug records (may be shorter when stripped)
};
ChunkInfo chunk_info(std::span<const std::uint8_t> retail);

} // namespace skate3::missions
