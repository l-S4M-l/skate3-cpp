// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/lua_chunk.hpp"
#include <array>
#include <cstring>
#include <stdexcept>

namespace skate3::missions {
namespace {
constexpr std::array<std::uint8_t, 12> kRetailHeader{0x1B, 'L', 'u', 'a', 0x51, 0x00, 0x01, 0x04, 0x04, 0x04, 0x04, 0x00};

[[noreturn]] void fail(const char* what) { throw std::runtime_error(std::string("Lua chunk: ") + what); }

// Walks a Lua 5.1 function record (lundump.c LoadFunction order). `out` (optional) receives the host-format copy.
struct Walker {
    std::span<const std::uint8_t> in;
    std::size_t at{};
    std::vector<std::uint8_t>* out{};
    int depth{};

    const std::uint8_t* take(std::size_t n) {
        if (n > in.size() - at) fail("truncated");
        const auto* p = in.data() + at;
        at += n;
        return p;
    }
    void copy(std::size_t n) {
        const auto* p = take(n);
        if (out) out->insert(out->end(), p, p + n);
    }
    std::uint32_t u32() {
        const auto* p = take(4);
        return std::uint32_t(p[0]) | std::uint32_t(p[1]) << 8 | std::uint32_t(p[2]) << 16 | std::uint32_t(p[3]) << 24;
    }
    std::uint32_t count() { // an int the format never writes negative
        const auto n = u32();
        if (n > 0x00FFFFFFu) fail("count out of range");
        if (out) for (int k = 0; k < 4; ++k) out->push_back(std::uint8_t(n >> (8 * k)));
        return n;
    }
    // size_t length (the terminating NUL counted; 0 = no string) + bytes. The length is the one field widened for the host.
    std::string string() {
        const auto n = u32();
        if (n > in.size() - at) fail("string past the end");
        if (out) {
            const std::uint64_t wide = n;
            for (int k = 0; k < 8; ++k) out->push_back(std::uint8_t(wide >> (8 * k)));
        }
        const auto* p = take(n);
        if (out) out->insert(out->end(), p, p + n);
        if (n == 0) return {};
        if (p[n - 1] != 0) fail("string without terminator");
        return std::string(reinterpret_cast<const char*>(p), n - 1);
    }
    struct Function {
        std::uint8_t parameters{};
        std::vector<std::string> strings;   // string constants by constant index ("" for others)
        std::vector<std::uint32_t> code;
        std::vector<std::string> locals;
        std::vector<Function> children;
    };
    Function function() {
        if (++depth > 64) fail("nesting too deep");
        Function f;
        string();          // source name
        copy(8);           // linedefined, lastlinedefined
        const auto* head = take(4); // nups, numparams, is_vararg, maxstacksize
        if (out) out->insert(out->end(), head, head + 4);
        f.parameters = head[1];
        const auto ncode = count();
        f.code.reserve(ncode);
        for (std::uint32_t i = 0; i < ncode; ++i) {
            const auto word = u32();
            f.code.push_back(word);
            if (out) for (int k = 0; k < 4; ++k) out->push_back(std::uint8_t(word >> (8 * k)));
        }
        const auto nconst = count();
        f.strings.resize(nconst);
        for (std::uint32_t i = 0; i < nconst; ++i) {
            const auto type = *take(1);
            if (out) out->push_back(type);
            switch (type) {
            case 0: break;                 // LUA_TNIL
            case 1: copy(1); break;        // LUA_TBOOLEAN
            case 3: copy(4); break;        // LUA_TNUMBER: 4-byte float, same on the host
            case 4: f.strings[i] = string(); break; // LUA_TSTRING
            default: fail("unknown constant type");
            }
        }
        const auto nproto = count();
        f.children.reserve(nproto);
        for (std::uint32_t i = 0; i < nproto; ++i) f.children.push_back(function());
        const auto nline = count();
        if (nline > (in.size() - at) / 4) fail("line info past the end");
        copy(std::size_t(nline) * 4);
        const auto nlocal = count();
        for (std::uint32_t i = 0; i < nlocal; ++i) {
            f.locals.push_back(string());
            copy(8); // startpc, endpc
        }
        const auto nup = count();
        for (std::uint32_t i = 0; i < nup; ++i) string();
        --depth;
        return f;
    }
    Function chunk() {
        const auto* header = take(kRetailHeader.size());
        if (std::memcmp(header, kRetailHeader.data(), kRetailHeader.size()) != 0) fail("not a retail-format Lua 5.1 chunk");
        if (out) {
            out->insert(out->end(), header, header + kRetailHeader.size());
            (*out)[8] = 8; // sizeof(size_t) on the host
        }
        auto f = function();
        if (at != in.size()) fail("trailing bytes");
        return f;
    }
};
} // namespace

std::vector<std::uint8_t> host_chunk(std::span<const std::uint8_t> retail) {
    std::vector<std::uint8_t> out;
    out.reserve(retail.size() + retail.size() / 4);
    Walker walker{retail, 0, &out};
    walker.chunk();
    return out;
}

ChunkInfo chunk_info(std::span<const std::uint8_t> retail) {
    Walker walker{retail};
    const auto top = walker.chunk();
    ChunkInfo info;
    // CLOSURE A Bx ; SETGLOBAL A Bx ; RETURN  (opcode in the low 6 bits: CLOSURE 36, SETGLOBAL 7)
    if (top.code.size() < 2 || (top.code[0] & 0x3F) != 36 || (top.code[1] & 0x3F) != 7) return info;
    const auto proto = top.code[0] >> 14, name = top.code[1] >> 14;
    if (proto >= top.children.size() || name >= top.strings.size()) return info;
    const auto& closure = top.children[proto];
    info.global = top.strings[name];
    info.parameters = closure.parameters;
    for (std::size_t i = 0; i < closure.parameters && i < closure.locals.size(); ++i) info.parameter_names.push_back(closure.locals[i]);
    return info;
}

} // namespace skate3::missions
