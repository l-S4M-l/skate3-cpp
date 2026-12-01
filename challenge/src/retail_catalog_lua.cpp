// SPDX-License-Identifier: GPL-3.0-only
// See retail_catalog_lua.hpp. Ports of tools/mission_data/export.py Lua51 (the chunk decoder), tools/mission_data/
// lua_literals.py calls() (the literal-call index) and tools/mission_data/prepare_district.py branch_split.
#include "retail_catalog_lua.hpp"
#include <bit>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace skate3::challenge::lua_static {
namespace {

enum Op : std::uint32_t {
    MOVE, LOADK, LOADBOOL, LOADNIL, GETUPVAL, GETGLOBAL, GETTABLE, SETGLOBAL, SETUPVAL, SETTABLE, NEWTABLE, SELF, ADD, SUB, MUL, DIV, MOD,
    POW, UNM, NOT, LEN, CONCAT, JMP, EQ, LT, LE, TEST, TESTSET, CALL, TAILCALL, RETURN, FORLOOP, FORPREP, TFORLOOP, SETLIST, CLOSE, CLOSURE,
    VARARG
};
struct Instruction {
    std::uint32_t op{}, a{}, b{}, c{}, bx{};
    std::int32_t sbx{};
};
struct Prototype {
    std::vector<Instruction> code;
    std::vector<Value> constants;
    std::vector<Prototype> children;
};

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> data) : data_(data) {
        const auto header = take(12);
        if (header[0] != 0x1B || header[1] != 'L' || header[2] != 'u' || header[3] != 'a' || header[4] != 0x51 || header[5] != 0)
            throw std::runtime_error("Lua chunk: not standard Lua 5.1 bytecode");
        little_ = header[6] != 0;
        int_ = header[7];
        size_t_ = header[8];
        const auto instruction = header[9];
        number_ = header[10];
        integral_ = header[11] != 0;
        if ((int_ != 4 && int_ != 8) || (size_t_ != 4 && size_t_ != 8) || instruction != 4 || (number_ != 4 && number_ != 8))
            throw std::runtime_error("Lua chunk: unsupported word sizes");
    }
    Prototype prototype(unsigned depth = 0) {
        if (depth > 100) throw std::runtime_error("Lua chunk: prototype depth limit");
        Prototype p;
        string();       // source name
        integer(int_);  // line defined
        integer(int_);  // last line defined
        take(4);        // upvalues, parameters, vararg, max stack
        const auto instructions = count();
        p.code.reserve(instructions);
        for (std::uint64_t i = 0; i < instructions; ++i) {
            const auto word = static_cast<std::uint32_t>(integer(4));
            Instruction ins;
            ins.op = word & 63u;
            ins.a = (word >> 6) & 255u;
            ins.b = word >> 23;
            ins.c = (word >> 14) & 511u;
            ins.bx = word >> 14;
            ins.sbx = static_cast<std::int32_t>(ins.bx) - 131071;
            p.code.push_back(ins);
        }
        const auto constants = count();
        for (std::uint64_t i = 0; i < constants; ++i) {
            Value v;
            const auto kind = take(1)[0];
            if (kind == 0) v.kind = Value::nil;
            else if (kind == 1) {
                v.kind = Value::boolean;
                v.flag = take(1)[0] != 0;
            } else if (kind == 3) {
                v.kind = Value::number;
                const auto bits = integer(number_);
                if (integral_) v.number_value = number_ == 4 ? double(static_cast<std::int32_t>(static_cast<std::uint32_t>(bits))) : double(static_cast<std::int64_t>(bits));
                else v.number_value = number_ == 4 ? double(std::bit_cast<float>(static_cast<std::uint32_t>(bits))) : std::bit_cast<double>(bits);
            } else if (kind == 4) {
                v.kind = Value::string;
                v.text = string();
            } else throw std::runtime_error("Lua chunk: unknown constant kind");
            p.constants.push_back(std::move(v));
        }
        const auto children = count();
        for (std::uint64_t i = 0; i < children; ++i) p.children.push_back(prototype(depth + 1));
        const auto lines = count();
        take(static_cast<std::size_t>(lines) * int_);
        const auto locals = count();
        for (std::uint64_t i = 0; i < locals; ++i) {
            string();
            integer(int_);
            integer(int_);
        }
        const auto upvalues = count();
        for (std::uint64_t i = 0; i < upvalues; ++i) string();
        return p;
    }
    bool done() const { return at_ == data_.size(); }

private:
    std::span<const std::uint8_t> data_;
    std::size_t at_ = 0;
    bool little_ = true, integral_ = false;
    std::uint8_t int_ = 4, size_t_ = 4, number_ = 4;

    std::span<const std::uint8_t> take(std::size_t n) {
        if (n > data_.size() - at_) throw std::runtime_error("Lua chunk: truncated");
        const auto out = data_.subspan(at_, n);
        at_ += n;
        return out;
    }
    std::uint64_t integer(std::size_t n) {
        const auto bytes = take(n);
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < n; ++i) v |= std::uint64_t(bytes[little_ ? i : n - 1 - i]) << (8 * i);
        return v;
    }
    std::uint64_t count() {
        const auto n = integer(int_);
        if (n > 1'000'000) throw std::runtime_error("Lua chunk: unreasonable table count");
        return n;
    }
    std::string string() {
        const auto n = integer(size_t_);
        if (!n) return {};
        const auto raw = take(static_cast<std::size_t>(n));
        if (raw.back() != 0) throw std::runtime_error("Lua chunk: string missing NUL");
        return std::string(reinterpret_cast<const char*>(raw.data()), raw.size() - 1);
    }
};

bool branches(const Prototype& p) {
    for (const auto& i : p.code)
        if (i.op == JMP || i.op == EQ || i.op == LT || i.op == LE || i.op == TEST || i.op == TESTSET || i.op == FORLOOP || i.op == TFORLOOP) return true;
    return false;
}

// lua_literals.calls: a conservative literal-call index of one prototype, then of its children. Registers are tracked in
// instruction order without following jumps.
void index_calls(const Prototype& p, const std::string& path, std::vector<Call>& out) {
    std::unordered_map<std::uint32_t, Value> regs;
    const bool branched = branches(p);
    const auto reg = [&](std::uint32_t n) {
        const auto it = regs.find(n);
        return it == regs.end() ? Value{} : it->second;
    };
    const auto constant = [&](std::uint32_t n) -> const Value& {
        if (n >= p.constants.size()) throw std::runtime_error("Lua chunk: constant index out of range");
        return p.constants[n];
    };
    for (std::uint32_t pc = 0; pc < p.code.size(); ++pc) {
        const auto& i = p.code[pc];
        switch (i.op) {
        case GETGLOBAL: {
            Value v;
            v.kind = Value::symbol;
            v.text = constant(i.bx).text;
            regs[i.a] = std::move(v);
            break;
        }
        case GETTABLE: {
            const Value base = reg(i.b);
            const Value key = i.c >= 256 ? constant(i.c - 256) : reg(i.c);
            Value v;
            if (base.kind == Value::symbol && key.kind == Value::string) {
                v.kind = Value::symbol;
                v.text = base.text + "." + key.text;
            }
            regs[i.a] = std::move(v);
            break;
        }
        case LOADK: regs[i.a] = constant(i.bx); break;
        case LOADBOOL: {
            Value v;
            v.kind = Value::boolean;
            v.flag = i.b != 0;
            regs[i.a] = v;
            break;
        }
        case MOVE: regs[i.a] = reg(i.b); break;
        case LOADNIL:
            for (std::uint32_t n = i.a; n <= i.b; ++n) {
                Value v;
                v.kind = Value::nil;
                regs[n] = v;
            }
            break;
        case CALL: {
            const Value fn = reg(i.a);
            Value result;
            result.kind = Value::call_result;
            result.text = "unknown";
            if (fn.kind == Value::symbol && !fn.text.empty()) {
                Call call;
                call.name = fn.text;
                if (i.b)
                    for (std::uint32_t n = i.a + 1; n < i.a + i.b; ++n) call.args.push_back(reg(n));
                call.pc = pc;
                call.prototype = path;
                call.has_control_flow = branched;
                out.push_back(std::move(call));
                result.text = fn.text;
            }
            regs[i.a] = std::move(result);
            break;
        }
        case RETURN: case SETGLOBAL: case SETTABLE: case CLOSURE: case CLOSE: case JMP: case TEST: case EQ: case LT: case LE: break;
        default: regs[i.a] = Value{}; break;
        }
    }
    for (std::size_t n = 0; n < p.children.size(); ++n) index_calls(p.children[n], path + "/" + std::to_string(n), out);
}

} // namespace

bool Handler::any_control_flow() const {
    for (const auto& c : calls)
        if (c.has_control_flow) return true;
    return false;
}
std::vector<const Call*> Handler::straight() const {
    std::vector<const Call*> out;
    for (const auto& c : calls)
        if (!(branch && c.prototype == "root/0" && branch->contains(c.pc))) out.push_back(&c);
    return out;
}
std::vector<const Call*> Handler::conditional() const {
    std::vector<const Call*> out;
    for (const auto& c : calls)
        if (branch && c.prototype == "root/0" && branch->contains(c.pc)) out.push_back(&c);
    return out;
}

Handler analyse(std::span<const std::uint8_t> chunk) {
    Reader reader(chunk);
    const Prototype root = reader.prototype();
    if (!reader.done()) throw std::runtime_error("Lua chunk: trailing bytes");
    Handler out;
    index_calls(root, "root", out.calls);
    // branch_split: the handler's function is prototype 0 of the chunk (`function h_<key>(...)`), else the chunk itself
    const Prototype& inner = root.children.empty() ? root : root.children.front();
    std::set<std::uint32_t> conditional;
    bool loops = false;
    for (std::uint32_t pc = 0; pc < inner.code.size() && !loops; ++pc) {
        const auto& i = inner.code[pc];
        if (i.op == FORLOOP || i.op == FORPREP || i.op == TFORLOOP) loops = true;
        else if (i.op == JMP) {
            if (i.sbx < 0) loops = true;
            else
                for (std::int32_t n = 0; n < i.sbx; ++n) conditional.insert(pc + 1 + static_cast<std::uint32_t>(n));
        }
    }
    if (!loops) out.branch = std::move(conditional);
    return out;
}

} // namespace skate3::challenge::lua_static
