// `Snd9::InterpretModule` 0x82c19c20: one pass over a module instance's bytecode.
//
// Each node is `{u8 op, u8 numRoutes, pad, routes {s32 src, s32 dst}[], s32 advance}`; the op
// runs on the state at the current data offset and returns a value, each route copies that value
// (`src == -1`) or another word of the current state to `dst`, and the data offset moves on by
// `advance`. Ops 0-5 and 37-39 go through `sndaemsfuncs`; the rest are inlined in the switch.
// "Round" below is the interpreter's `fctiwz(x +/- 0.5)` on single precision.
// C++ port of skate2-audio `aems/interpret.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "aems.hpp"

namespace skate3::viewer::audio::rwac::aems {

// The free functions of the Rust module `aems::interpret`.
namespace interpret_ops {

// `fctiwz`: truncation, saturating, NaN to `i32::MIN` (rwac_math.hpp's `fctiwz`).

// The interpreter's rounding: half away from zero (`f29` = 0.5).
inline std::int32_t round(float value) {
    if (value < 0.0f) return fctiwz(value - 0.5f);
    return fctiwz(value + 0.5f);
}

// `(f32)(s32)x` (`extsw`, `fcfid`, `frsp`). (Rust `float`, a C++ keyword.)
inline float float_(std::int32_t x) { return static_cast<float>(static_cast<double>(x)); }

// COUNTER: an override inside [min, max] wins; a trigger steps by the signed direction and
// wraps.
inline std::int32_t counter(std::span<std::uint8_t> data, std::size_t at) {
    const auto override_value = rd32(data, at + 0x14);
    const auto min = rd32(data, at);
    const auto max = rd32(data, at + 4);
    if (!(override_value < min) && override_value <= max) return override_value;
    auto value = rd32(data, at + 8);
    if (rd32(data, at + 0x10) <= 0) return value;
    value = detail::wrapping_add(static_cast<std::int32_t>(static_cast<std::int8_t>(rd8(data, at + 0xC))), value);
    wr32(data, at + 8, value);
    if (value > max) {
        wr32(data, at + 8, min);
        return min;
    }
    if (value < min) wr32(data, at + 8, max);
    return rd32(data, at + 8);
}

// RANGETRIG: one pulse on entering the trip range, re-armed inside the reset range.
inline std::int32_t range_trigger(std::span<std::uint8_t> data, std::size_t at) {
    const auto input = rd32(data, at + 0x14);
    if (input >= rd32(data, at) && input <= rd32(data, at + 4)) {
        if (rd8(data, at + 0x10) == 0) {
            wr8(data, at + 0x10, 1);
            wr8(data, at + 0x11, 1);
            return 1;
        }
    } else if (input >= rd32(data, at + 8) && input <= rd32(data, at + 0xC)) {
        wr8(data, at + 0x10, 0);
    }
    wr8(data, at + 0x11, 0);
    return 0;
}

// DELAYTRIG: a trigger restarts the clock; one pulse when it reaches the delay (ms).
inline std::int32_t delay_trigger(std::span<std::uint8_t> data, std::size_t at, float period) {
    if (rd32(data, at + 8) != 0) {
        wrf(data, at, 0.0f);
    } else if (rdf(data, at) < 0.0f) {
        wr8(data, at + 4, 0);
        return 0;
    }
    const auto time = rdf(data, at);
    if (!(time < float_(rd32(data, at + 0xC)))) {
        wrf(data, at, -1.0f);
        wr8(data, at + 4, 1);
        return 1;
    }
    wrf(data, at, time + period);
    wr8(data, at + 4, 0);
    return 0;
}

// STATEGEN: the value of the first set trigger becomes the output.
inline std::int32_t state_generator(std::span<std::uint8_t> data, std::size_t at) {
    const auto inputs = at + std::size_t{rd16(data, at)};
    const auto count = std::size_t{rd8(data, at + 2)};
    for (std::size_t i = 0; i < count; ++i) {
        if (rd32(data, inputs + 4 * i) != 0) {
            const auto value = rd32(data, at + 8 + 4 * i);
            wr32(data, at + 4, value);
            return value;
        }
    }
    return rd32(data, at + 4);
}

// ENVELOPE: control 1 starts (from `initialvalue`), 3 jumps to the release segment, 2 holds;
// a finished last segment, or any other control, leaves 0.
inline std::int32_t envelope(std::span<std::uint8_t> data, std::size_t at, float period) {
    const auto input = at + std::size_t{rd16(data, at)};
    const auto control = rd32(data, input);
    const auto previous = rd8(data, at + 2);
    const auto set_segment = [&](std::span<std::uint8_t> d, std::size_t segment, float from) {
        const auto duration = rdf(d, at + 0x18 + 8 * segment);
        wrf(d, at + 4, duration);
        const auto delta = (rdf(d, at + 0x1C + 8 * segment) - from) / duration;
        wrf(d, at + 8, delta);
        wrf(d, at + 8, delta * period);
    };
    const auto release = static_cast<std::int16_t>(rd16(data, at + 0x12));
    if (control == 1 && previous == 0) {
        wr8(data, at + 3, 0);
        const auto initial = rdf(data, at + 0x14);
        wrf(data, at + 0xC, initial);
        set_segment(data, 0, initial);
    } else if (control == 3 && previous != 3 && std::int32_t{rd8(data, at + 3)} < std::int32_t{release}) {
        const auto segment = static_cast<std::uint8_t>(release);
        wr8(data, at + 3, segment);
        const auto output = rdf(data, at + 0xC);
        set_segment(data, std::size_t{segment}, output);
    } else if ((control == 1 || control == 3) && rd8(data, at + 3) < rd8(data, at + 0x10)) {
        const auto remaining = rdf(data, at + 4) - period;
        wrf(data, at + 4, remaining);
        if (remaining > 0.0f) {
            const auto output = rdf(data, at + 8) + rdf(data, at + 0xC);
            wrf(data, at + 0xC, output);
        } else {
            const auto segment = std::size_t{rd8(data, at + 3)};
            const auto target = rdf(data, at + 0x1C + 8 * segment);
            const auto next = static_cast<std::uint8_t>(rd8(data, at + 3) + 1);
            wr8(data, at + 3, next);
            wrf(data, at + 0xC, target);
            if (next < rd8(data, at + 0x10)) {
                set_segment(data, std::size_t{next}, target);
            } else {
                wrf(data, at + 0xC, 0.0f);
            }
        }
    } else if (control != 2) {
        wrf(data, at + 0xC, 0.0f);
    }
    wr8(data, at + 2, static_cast<std::uint8_t>(rd32(data, input)));
    return round(rdf(data, at + 0xC));
}

// DELAYLINE: a changed delay (ms, negative written back as 0) moves the write slot that many
// timer periods ahead of the read slot; each pass writes the input and reads the delayed value.
inline std::int32_t delay_line(std::span<std::uint8_t> data, std::size_t at, float period) {
    const auto inputs = at + std::size_t{rd16(data, at)};
    const auto delay = rd32(data, inputs + 4);
    if (delay != rd32(data, at + 8)) {
        wr32(data, at + 8, delay);
        if (delay < 0) wr32(data, inputs + 4, 0);
        const auto slots = std::int32_t{rd16(data, at + 2)};
        auto steps = fctiwz(float_(rd32(data, inputs + 4)) / period + 0.5f);
        if (!(steps < slots)) steps = slots - 1;
        wr16(data, at + 4, static_cast<std::uint16_t>(detail::wrapping_add(std::int32_t{rd16(data, at + 6)}, steps)));
    }
    const auto slots = rd16(data, at + 2);
    const auto write = rd16(data, at + 4);
    if (!(write < slots)) wr16(data, at + 4, static_cast<std::uint16_t>(write - slots));
    if (!(rd16(data, at + 6) < slots)) wr16(data, at + 6, 0);
    const auto write_slot = std::size_t{rd16(data, at + 4)};
    const auto value = rd32(data, inputs);
    wr32(data, at + 0xC + 4 * write_slot, value);
    const auto read = rd16(data, at + 6);
    const auto output = rd32(data, at + 0xC + 4 * std::size_t{read});
    wr16(data, at + 4, static_cast<std::uint16_t>(rd16(data, at + 4) + 1));
    wr16(data, at + 6, static_cast<std::uint16_t>(read + 1));
    return output;
}

// `SNDAEMSI_updatedemux` 0x82c183a8: the previous output slot clears, the selected one takes
// the value; returns the first output.
inline std::int32_t demux(std::span<std::uint8_t> data, std::size_t at) {
    const auto previous = static_cast<std::ptrdiff_t>(static_cast<std::int16_t>(rd16(data, at + 2)));
    wr32(data, static_cast<std::size_t>(static_cast<std::ptrdiff_t>(at) + 4 * (previous + 2)), 0);
    const auto control = rd32(data, at + 4);
    if (control > 0 && control <= std::int32_t{rd8(data, at)}) {
        const auto value = rd32(data, at + 8);
        wr32(data, at + 4 * (static_cast<std::size_t>(control) + 2), value);
        wr16(data, at + 2, static_cast<std::uint16_t>(control));
    }
    return rd32(data, at + 0xC);
}

// OSCILLATOR: sine (`iSNDsin` of the phase in 1024ths, times amplitude / 65536), square, saw or
// triangle of the phase, then the phase advances by the timer period over the period (ms).
inline std::int32_t oscillator(std::span<std::uint8_t> data, std::size_t at, float period) {
    const auto cycle = rd32(data, at + 8);
    if (cycle <= 0) return 0;
    const auto amplitude = float_(rd32(data, at + 0xC));
    const auto step = period / float_(cycle);
    while (!(rdf(data, at + 4) < 1.0f)) wrf(data, at + 4, rdf(data, at + 4) - 1.0f);
    const auto phase = rdf(data, at + 4);
    float value;
    switch (rd8(data, at)) {
    case 0: value = (float_(snd_sin(round(phase * 1024.0f))) * amplitude) * std::bit_cast<float>(0x3780'0000u); break;
    case 1: value = phase < 0.5f ? 0.0f : amplitude; break;
    case 2: value = phase * amplitude; break;
    default:
        if (phase < 0.5f) {
            value = (phase * amplitude) * 2.0f;
        } else {
            value = ((1.0f - phase) * amplitude) * 2.0f;
        }
        break;
    }
    wrf(data, at + 4, rdf(data, at + 4) + step);
    return round(value);
}

// RAMP: a changed target or duration sets the step `(target - current) / duration * period /
// 4096`; each pass moves `scale` steps and stops at the target.
inline std::int32_t ramp(std::span<std::uint8_t> data, std::size_t at, float period) {
    const auto target_value = rd32(data, at + 0x18);
    const auto target = float_(target_value);
    const auto current = rdf(data, at);
    if (target == current) return target_value;
    if (target_value != rd32(data, at + 8) || rd32(data, at + 0x10) != rd32(data, at + 0xC)) {
        const auto duration = rd32(data, at + 0x10);
        wr32(data, at + 8, target_value);
        wr32(data, at + 0xC, duration);
        if (duration <= 0) {
            wrf(data, at, target);
            return target_value;
        }
        const auto delta = target - current;
        wrf(data, at + 4, delta);
        wrf(data, at + 4, ((delta / float_(duration)) * period) * std::bit_cast<float>(0x3980'0000u));
    }
    const auto delta = rdf(data, at + 4);
    const auto next = fmadd(float_(rd32(data, at + 0x14)), delta, current);
    wrf(data, at, next);
    if ((delta < 0.0f && !(next >= target)) || (!(delta < 0.0f) && !(next <= target))) wrf(data, at, target);
    return round(rdf(data, at));
}

} // namespace interpret_ops

inline std::span<const std::uint8_t> Aems::data(std::size_t slot) const {
    return instances[slot] ? std::span<const std::uint8_t>(instances[slot]->data) : std::span<const std::uint8_t>{};
}

inline std::span<std::uint8_t> Aems::data_mut(std::size_t slot) {
    return instances[slot] ? std::span<std::uint8_t>(instances[slot]->data) : std::span<std::uint8_t>{};
}

// The bytes the bank's static-data pointers (kept as bank offsets) refer to.
inline std::span<const std::uint8_t> Aems::bank_bytes(std::size_t slot) const {
    if (!instances[slot]) return {};
    const auto bank = instances[slot]->bank;
    if (bank >= banks.size() || !banks[bank]) return {};
    return banks[bank]->resident;
}

// One `InterpretModule` call for `slot`. A triggered DESTROY (always the module's last node)
// frees the instance and ends the pass.
inline void Aems::interpret(AudioCore& core, std::size_t slot) {
    if (!instances[slot]) return;
    const auto& instance = *instances[slot];
    if (instance.bank >= banks.size() || !banks[instance.bank]) return;
    const auto& bank = *banks[instance.bank];
    if (instance.module >= bank.modules.size()) return;
    const auto& parsed = bank.modules[instance.module];
    // (Rust copies the code out of the bank to satisfy the borrow checker; the pass never changes
    // `banks` or a bank's `resident`, so a view of it reads the same bytes.)
    const std::span<const std::uint8_t> code =
        parsed.pcode <= bank.resident.size() ? std::span<const std::uint8_t>(bank.resident).subspan(parsed.pcode) : std::span<const std::uint8_t>{};
    std::size_t pc = 0;
    std::size_t at = INSTANCE_HEADER;
    const bool trace = detail::env_set("SKATE2_TRACE_AEMS_OPS");
    if (trace) std::fprintf(stderr, "aems %zu pass %s#%d\n", slot, bank.name.c_str(), parsed.id);
    std::size_t node = 0;
    for (;;) {
        const auto op = rd8(code, pc);
        if (op == 0xFF) return;
        const auto routes = std::size_t{rd8(code, pc + 1)};
        const auto [value, destroyed] = execute(core, slot, op, at);
        if (trace) std::fprintf(stderr, "aems %zu node %zu @%#zx op %u -> %d\n", slot, node, at, static_cast<unsigned>(op), value);
        node += 1;
        if (destroyed) return;
        const auto data = data_mut(slot);
        for (std::size_t route = 0; route < routes; ++route) {
            const auto src = rd32(code, pc + 4 + 8 * route);
            const auto dst = rd32(code, pc + 8 + 8 * route);
            const auto word = src == -1 ? value : rd32(data, at + static_cast<std::size_t>(src));
            wr32(data, at + static_cast<std::size_t>(dst), word);
        }
        const auto advance = rd32(code, pc + 4 + 8 * routes);
        pc += 8 + 8 * routes;
        at = at + static_cast<std::size_t>(advance);
    }
}

// Runs node `op` on the state at `at`; returns its value and whether it destroyed the
// instance.
inline std::pair<std::int32_t, bool> Aems::execute(AudioCore& core, std::size_t slot, std::uint8_t op, std::size_t at) {
    using namespace interpret_ops;
    const auto period = timer.period;
    std::int32_t value = 0;
    switch (op) {
    // SNDAEMSI_UpdateClassDestructor 0x82c174c8.
    case 0: {
        const auto d = data_mut(slot);
        value = rd32(d, at + 0x10);
        wr32(d, at + 0x10, 0);
        break;
    }
    // ClassData (`lwz r3, 0x14(r3)`), GlobalVariable (`lwz r3, 0x18(r3)`).
    case 1: value = rd32(data(slot), at + 0x14); break;
    case 2: value = rd32(data(slot), at + 0x18); break;
    // SNDAEMSI_updatecreate 0x82c174e0.
    case 3: {
        const auto d = data_mut(slot);
        value = rd32(d, at);
        wr32(d, at, 0);
        break;
    }
    // SNDAEMSI_updatedestroy 0x82c174f8.
    case 4:
        if (rd32(data(slot), at + 0xC) != 0) {
            destroy_instance(core, slot);
            return {0, true};
        }
        value = 0;
        break;
    case 5: value = call_function_node(slot, at); break;
    case 6: value = counter(data_mut(slot), at); break;
    case 7:
        if (rd32(data(slot), at + 0xC) == 0) {
            value = rd32(data(slot), at + 8);
        } else {
            const auto random_value = random.next_u32();
            const auto d = data_mut(slot);
            const auto range = static_cast<std::uint32_t>(rd32(d, at + 4));
            if (range != 0) {
                value = static_cast<std::int32_t>(random_value % range + static_cast<std::uint32_t>(rd32(d, at)));
            } else {
                value = rd32(d, at + 8);
            }
            wr32(d, at + 8, value);
        }
        break;
    case 8: value = random_shuffle(slot, at); break;
    case 9: value = random_weighted(slot, at); break;
    case 10: value = range_trigger(data_mut(slot), at); break;
    case 11: value = delay_trigger(data_mut(slot), at, period); break;
    case 12: value = state_generator(data_mut(slot), at); break;
    case 13: {
        const auto d = data(slot);
        const auto count = std::size_t{rd8(d, at)};
        bool any = false;
        for (std::size_t i = 0; i < count && !any; ++i) any = rd32(d, at + 4 + 4 * i) != 0;
        value = any ? 1 : 0;
        break;
    }
    case 14: value = envelope(data_mut(slot), at, period); break;
    case 15: value = table(slot, at); break;
    case 16: value = delay_line(data_mut(slot), at, period); break;
    case 17: {
        const auto d = data(slot);
        const auto control = rd32(d, at + 4);
        if (control <= 0 || control > std::int32_t{rd8(d, at)}) {
            value = 0;
        } else {
            value = rd32(d, at + 4 * (static_cast<std::size_t>(control) + 1));
        }
        break;
    }
    case 18: value = demux(data_mut(slot), at); break;
    case 19:
    case 20: {
        const auto d = data(slot);
        const auto count = rd8(d, at);
        value = rd32(d, at + 4);
        if (count > 1) {
            for (std::size_t i = 1; i < std::size_t{count}; ++i) {
                const auto input = rd32(d, at + 4 + 4 * i);
                if ((op == 19 && input < value) || (op == 20 && input > value)) value = input;
            }
        }
        break;
    }
    case 21: {
        const auto d = data(slot);
        const auto count = rd8(d, at);
        auto product = float_(rd32(d, at + 8));
        if (count > 1) {
            for (std::size_t i = 1; i < std::size_t{count}; ++i) product = float_(rd32(d, at + 8 + 4 * i)) * product;
        }
        value = round(rdf(d, at + 4) * product);
        break;
    }
    case 22: {
        const auto d = data(slot);
        const auto count = rd8(d, at);
        auto sum = rd32(d, at + 4);
        if (count > 1) {
            for (std::size_t i = 1; i < std::size_t{count}; ++i) sum = detail::wrapping_add(rd32(d, at + 4 + 4 * i), sum);
        }
        value = sum;
        break;
    }
    case 23: {
        const auto d = data(slot);
        value = detail::wrapping_sub(rd32(d, at), rd32(d, at + 4));
        break;
    }
    case 24: {
        const auto d = data(slot);
        value = detail::wrapping_mul(rd32(d, at + 4), rd32(d, at));
        break;
    }
    case 25:
    case 26: {
        const auto d = data(slot);
        const auto a = rd32(d, at);
        const auto b = rd32(d, at + 4);
        if (b == 0) {
            value = 0;
        } else if (op == 25) {
            value = detail::wrapping_div(a, b);
        } else {
            value = detail::wrapping_sub(a, detail::wrapping_mul(detail::wrapping_div(a, b), b));
        }
        break;
    }
    case 27: value = player_node(core, slot, at); break;
    case 28: value = oscillator(data_mut(slot), at, period); break;
    case 29: value = ramp(data_mut(slot), at, period); break;
    case 30: {
        const auto d = data(slot);
        const auto count = rd8(d, at);
        auto sum = rd32(d, at + 8);
        if (count > 1) {
            for (std::size_t i = 1; i < std::size_t{count}; ++i) sum = detail::wrapping_add(sum, rd32(d, at + 8 + 4 * i));
        }
        const auto max = rd32(d, at + 4);
        value = sum > max ? max : sum;
        break;
    }
    case 31: {
        const auto d = data(slot);
        const auto difference = detail::wrapping_sub(rd32(d, at + 4), rd32(d, at + 8));
        const auto min = rd32(d, at);
        value = difference >= min ? difference : min;
        break;
    }
    case 32: {
        const auto d = data(slot);
        const auto product = detail::wrapping_mul(rd32(d, at + 8), rd32(d, at + 4));
        const auto max = rd32(d, at);
        value = product <= max ? product : max;
        break;
    }
    case 33:
    case 34: {
        const auto d = data(slot);
        const auto a = rd32(d, at);
        const auto b = rd32(d, at + 4);
        value = ((op == 33 && a < b) || (op == 34 && a > b)) ? a : b;
        break;
    }
    case 35: {
        const auto d = data(slot);
        value = round((float_(rd32(d, at + 8)) * float_(rd32(d, at + 4))) * rdf(d, at));
        break;
    }
    case 36: {
        const auto d = data(slot);
        value = detail::wrapping_add(rd32(d, at + 4), rd32(d, at));
        break;
    }
    // UpdateFunction 0x82c18b60.
    case 37: {
        const auto d = data_mut(slot);
        value = std::int32_t{rd8(d, at + 0x19)};
        wr8(d, at + 0x19, 0);
        break;
    }
    case 38: value = control_class_node(slot, at); break;
    case 39: value = set_global_node(slot, at); break;
    default: value = 0; break;
    }
    return {value, false};
}

// `UpdateCallFunction` 0x82c17748: optionally clamp the parameters to their
// `ParameterClampDesc`s, and call the function while `triggered` is set.
inline std::int32_t Aems::call_function_node(std::size_t slot, std::size_t at) {
    auto d = data_mut(slot);
    const bool clamp = rd8(d, at + 8) != 0;
    const auto count = std::size_t{rd8(d, at + 9)};
    const auto inputs = clamp ? at + 0xC + 8 * count : at + 0xC;
    if (clamp) {
        for (std::size_t i = 0; i < count; ++i) {
            const auto min = rd32(d, at + 0xC + 8 * i);
            const auto max = rd32(d, at + 0x10 + 8 * i);
            auto value = rd32(d, inputs + 4 + 4 * i);
            if (value < min) {
                value = min;
            } else if (value > max) {
                value = max;
            }
            wr32(d, inputs + 4 + 4 * i, value);
        }
    }
    if (rd32(d, inputs) != 0) {
        Handle handle{static_cast<std::uint32_t>(rd32(d, at)), rd32(d, at + 4)};
        std::vector<std::int32_t> parameters;
        for (std::size_t i = 0; i < count; ++i) parameters.push_back(rd32(d, inputs + 4 + 4 * i));
        function_call(handle, parameters);
        d = data_mut(slot);
        wr32(d, at, static_cast<std::int32_t>(handle.private_));
        wr32(d, at + 4, handle.key);
    }
    return 0;
}

// `UpdateControlClass` 0x82c177f8 (no shipped bank uses it): destroy releases the class;
// create instantiates it once; otherwise the parameters update it. Returns its refcount.
inline std::int32_t Aems::control_class_node(std::size_t slot, std::size_t at) {
    auto d = data_mut(slot);
    const bool clamp = rd8(d, at + 0xC) != 0;
    const auto count = std::size_t{rd8(d, at + 0xD)};
    const auto inputs = clamp ? at + 0x10 + 8 * count : at + 0x10;
    const auto clamp_parameters = [&](std::span<std::uint8_t> bytes) {
        if (clamp) {
            for (std::size_t i = 0; i < count; ++i) {
                const auto min = rd32(bytes, at + 0x10 + 8 * i);
                const auto max = rd32(bytes, at + 0x14 + 8 * i);
                auto value = rd32(bytes, inputs + 8 + 4 * i);
                if (value < min) {
                    value = min;
                } else if (value > max) {
                    value = max;
                }
                wr32(bytes, inputs + 8 + 4 * i, value);
            }
        }
    };
    const auto class_id = static_cast<std::uint32_t>(rd32(d, at + 8));
    if (rd32(d, inputs + 4) != 0) {
        if (class_id != 0) {
            class_release(class_id);
            wr32(data_mut(slot), at + 8, 0);
        }
    } else if (rd32(d, inputs) != 0) {
        if (class_id == 0) {
            clamp_parameters(d);
            std::vector<std::int32_t> parameters;
            for (std::size_t i = 0; i < count; ++i) parameters.push_back(rd32(d, inputs + 8 + 4 * i));
            Handle handle{static_cast<std::uint32_t>(rd32(d, at)), rd32(d, at + 4)};
            const auto [result, created] = class_create(handle, parameters);
            d = data_mut(slot);
            wr32(d, at, static_cast<std::int32_t>(handle.private_));
            wr32(d, at + 4, handle.key);
            wr32(d, at + 8, result < 0 ? 0 : static_cast<std::int32_t>(created));
        }
    } else if (class_id != 0) {
        clamp_parameters(d);
        std::vector<std::int32_t> parameters;
        for (std::size_t i = 0; i < count; ++i) parameters.push_back(rd32(d, inputs + 8 + 4 * i));
        send_parameters(class_id, parameters);
    }
    const auto current = static_cast<std::uint32_t>(rd32(data(slot), at + 8));
    const auto* class_data = csis.class_(current);
    return class_data ? class_data->ref_count : 0;
}

// `UpdateSetGlobalVariable` 0x82c179a0: a changed input, clamped, sets the global.
inline std::int32_t Aems::set_global_node(std::size_t slot, std::size_t at) {
    auto d = data_mut(slot);
    const auto value = rd32(d, at + 0x14);
    if (rd32(d, at + 0x10) == value) return 0;
    wr32(d, at + 0x10, value);
    const auto min = rd32(d, at + 8);
    const auto max = rd32(d, at + 0xC);
    const auto clamped = value < min ? min : (value > max ? max : value);
    Handle handle{static_cast<std::uint32_t>(rd32(d, at)), rd32(d, at + 4)};
    global_set(handle, clamped);
    d = data_mut(slot);
    wr32(d, at, static_cast<std::int32_t>(handle.private_));
    wr32(d, at + 4, handle.key);
    return 0;
}

// RANDOMSHUFFLE: a shuffle bag of `range` entries from `numbersetindex` on; a pass boundary
// sets `avoidrepeat` so the last pick is not drawn first.
inline std::int32_t Aems::random_shuffle(std::size_t slot, std::size_t at) {
    const auto input = std::size_t{rd16(data(slot), at)};
    if (rd32(data(slot), at + input) == 0) return rd32(data(slot), at + 0xC);
    const auto random_value = random.next_u32();
    const auto d = data_mut(slot);
    const auto index32 = std::uint32_t{rd16(d, at + 8)};
    const auto avoid = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(rd8(d, at + 3))));
    const auto range = std::uint32_t{rd16(d, at + 0xA)};
    const auto span = range - avoid - index32;
    if (span == 0) return rd32(d, at + 0xC);
    const auto offset = random_value % span;
    const auto pick = static_cast<std::size_t>(index32 + offset);
    const auto index = static_cast<std::size_t>(index32);
    if (rd8(d, at + 2) == 1) {
        const auto chosen = rd8(d, at + 0x10 + pick);
        wr32(d, at + 0xC, std::int32_t{chosen});
        const auto swapped = rd8(d, at + 0x10 + index);
        wr8(d, at + 0x10 + pick, swapped);
        wr8(d, at + 0x10 + index, chosen);
    } else {
        const auto chosen = rd16(d, at + 0x10 + 2 * pick);
        wr32(d, at + 0xC, std::int32_t{chosen});
        const auto swapped = rd16(d, at + 0x10 + 2 * index);
        wr16(d, at + 0x10 + 2 * pick, swapped);
        wr16(d, at + 0x10 + 2 * index, chosen);
    }
    const auto next = static_cast<std::uint16_t>(rd16(d, at + 8) + 1);
    const auto value = detail::wrapping_add(rd32(d, at + 4), rd32(d, at + 0xC));
    wr16(d, at + 8, next);
    wr32(d, at + 0xC, value);
    if (next < rd16(d, at + 0xA)) {
        wr8(d, at + 3, 0);
    } else {
        wr16(d, at + 8, 0);
        wr8(d, at + 3, 1);
    }
    return value;
}

// RANDOMWEIGHTED: `rand() % 100` against the running sum of the table's signed 8-bit weights.
inline std::int32_t Aems::random_weighted(std::size_t slot, std::size_t at) {
    if (rd32(data(slot), at + 0x10) == 0) return rd32(data(slot), at + 0xC);
    const auto draw = random.next_u32() % 100u;
    const auto table_at = static_cast<std::size_t>(rd32(data(slot), at));
    const auto range = rd32(data(slot), at + 8);
    std::uint32_t sum = 0;
    std::optional<std::int32_t> chosen;
    for (std::size_t i = 0; i < static_cast<std::size_t>(std::max(range, 0)); ++i) {
        sum = sum + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(rd8(bank_bytes(slot), table_at + 0x10 + i))));
        if (sum > draw) {
            chosen = static_cast<std::int32_t>(i);
            break;
        }
    }
    const auto d = data_mut(slot);
    if (chosen) wr32(d, at + 0xC, detail::wrapping_add(rd32(d, at + 4), *chosen));
    return rd32(d, at + 0xC);
}

// TABLE: a changed input, clamped to the table's range, reads an entry directly (resolution
// 1) or interpolates between `round(x * resolution - 0.5)` and the next entry.
inline std::int32_t Aems::table(std::size_t slot, std::size_t at) {
    using namespace interpret_ops;
    const auto d = data(slot);
    const auto input = rd32(d, at + 0xC);
    if (input == rd32(d, at + 4)) return rd32(d, at + 8);
    const auto table_at = static_cast<std::size_t>(rd32(d, at));
    const auto bank = bank_bytes(slot);
    const auto min = rd32(bank, table_at + 4);
    const auto max = rd32(bank, table_at + 8);
    const auto x = detail::wrapping_sub(input < min ? min : (input > max ? max : input), min);
    const auto resolution = rdf(bank, table_at + 0xC);
    const auto size = rd8(bank, table_at);
    const auto entry = [&](std::int32_t i) -> std::int32_t {
        const auto base = static_cast<std::ptrdiff_t>(table_at) + 0x10;
        switch (size) {
        case 2: return std::int32_t{static_cast<std::int16_t>(rd16(bank, static_cast<std::size_t>(base + 2 * static_cast<std::ptrdiff_t>(i))))};
        case 1: return std::int32_t{static_cast<std::int8_t>(rd8(bank, static_cast<std::size_t>(base + static_cast<std::ptrdiff_t>(i))))};
        default: return rd32(bank, static_cast<std::size_t>(base + 4 * static_cast<std::ptrdiff_t>(i)));
        }
    };
    std::int32_t value;
    if (resolution == 1.0f) {
        value = entry(x);
    } else {
        const auto position = float_(x) * resolution;
        const auto index = round(position - 0.5f);
        const auto fraction = position - float_(index);
        auto next = detail::wrapping_add(index, 1);
        const auto count = std::int32_t{rd16(bank, table_at + 2)};
        if (!(next < count)) next = count - 1;
        const auto a = float_(entry(index));
        const auto b = float_(entry(next));
        value = round(fmadd(b - a, fraction, a));
    }
    const auto w = data_mut(slot);
    wr32(w, at + 4, input);
    wr32(w, at + 8, value);
    return value;
}

} // namespace skate3::viewer::audio::rwac::aems
