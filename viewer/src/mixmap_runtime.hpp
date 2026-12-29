// MixMap graph construction and controller I/O.
// The binary layout and graph expansion rules follow the TU3 MixMap reference.
#pragma once

#include "mixmap_format.hpp"
#include "mixmap_tables.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <functional>
#include <sstream>
#include <string>
#include <cstdint>
#include <map>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace skate3::viewer::audio {

namespace mixmap_keys {
inline constexpr std::uint32_t KEY_MASK = 0xE0FFFFF0u;
inline constexpr std::size_t ENABLE_WORD = 15;
inline constexpr std::array<std::size_t, 14> RETAIL_INSTANCES{1, 2, 1, 10, 4, 15, 5, 5, 5, 3, 3, 0, 5, 7};
constexpr std::uint32_t obj(std::uint32_t slot, std::uint32_t object, std::uint32_t group = 0) {
    return 0x40000000u | (slot << 16) | (group << 11) | (object << 4);
}
constexpr std::uint32_t ctl(std::uint32_t slot, std::uint32_t object, std::uint32_t group = 0) {
    return 0x60000000u | (slot << 16) | (group << 11) | (object << 4);
}
constexpr std::uint32_t master = obj(0, 2);
constexpr std::uint32_t ambience = obj(2, 0);
constexpr std::uint32_t emitter(std::uint32_t group) { return obj(6, 0, group); }
// The Music object's volume outputs by eMusicVolType (0 chase, 1 race, 2 contest, 3 DJ, 4 skatepark, 5 front end, 6 Music Player, 7 a challenge's own songs,
// 8 film replay), as SFXObj_Music::ProcessUpdate 824D17F0 fills its mVol array; the outputs between them are low-pass frequencies.
inline constexpr std::array<std::size_t, 9> MUSIC_VOLUME{0, 1, 2, 3, 25, 4, 5, 18, 21};
}

class MixMapRuntime {
    struct Controller {
        std::uint32_t key{};
        std::array<std::int32_t, 16> inputs{};
        std::array<std::uint32_t, 16> outputs{};
        bool has_outputs{};
        std::uint16_t hold{}, held_set{};
        std::array<std::int32_t, 16> held{};
    };
    struct Ref {
        enum class Kind : std::uint8_t { controller, product, lookup, envelope, sum, output, missing } kind{Kind::missing};
        std::size_t index{};
        std::size_t input{};
    };
    struct InputEntry { std::uint32_t key{}; Ref source; std::int32_t linear{32767}, mb{}; };
    struct Product { std::size_t input{}; std::int32_t offset{}, depth{}; std::vector<Ref> refs; std::int32_t mb{}; };
    struct Lookup {
        std::vector<MixMapVariant> variants;
        std::size_t variant{}, controller{};
        std::uint32_t angle{};
        std::int32_t mb{}, linear{32767}, doppler{};
    };
    struct Envelope {
        std::uint32_t kind{};
        bool gated{}, linear{}, retrigger{}, boost{};
        std::array<std::uint32_t, 3> curves{};
        std::int32_t sustain{}, offset{}, depth{};
        Ref trigger;
        std::array<float, 4> ms{};
        std::vector<Ref> refs;
        std::uint32_t stage{};
        float elapsed{};
        std::int32_t start{}, level{}, mb{};
        float t0{};
    };
    struct Sum { std::int32_t min{}, max{}; std::vector<Ref> refs; std::int32_t value{}; };
    struct OutputSum {
        std::uint32_t kind{};
        std::int32_t base{};
        std::size_t dest{};
        std::vector<std::size_t> special;
        std::vector<MixMapOutputWord> outs;
        std::vector<Ref> refs;
        std::int32_t value{kMixMapSilentMb};
    };
    using NodeKey = std::tuple<std::uint8_t, std::uint32_t, std::uint32_t, std::uint32_t>;
    struct NodeRef { std::uint8_t kind{}; std::size_t index{}; };

    MixMapTables tables_;
    std::vector<Controller> controllers_;
    std::unordered_map<std::uint32_t, std::size_t> by_key_;
    std::vector<InputEntry> entries_;
    std::vector<std::size_t> order_;
    std::vector<Product> products_;
    std::vector<Lookup> lookups_;
    std::vector<Envelope> envelopes_;
    std::vector<Sum> sums_;
    std::vector<OutputSum> outputs_;
    std::vector<std::size_t> holding_;
    std::vector<std::tuple<std::size_t, std::uint16_t, std::array<std::int32_t, 16>>> saved_;
    float dt_ms_{};
    std::uint64_t ticks_{};
    std::uint32_t mode_{0xFFFFFFFFu};

    struct Builder {
        const std::vector<std::size_t>& instances;
        std::vector<Controller>& controllers;
        std::unordered_map<std::uint32_t, std::size_t>& by_key;
        std::size_t controller(std::uint32_t key) {
            key &= mixmap_keys::KEY_MASK;
            if (const auto it = by_key.find(key); it != by_key.end()) return it->second;
            const auto at = controllers.size();
            Controller c; c.key = key;
            controllers.push_back(c);
            by_key.emplace(key, at);
            return at;
        }
        std::vector<std::uint32_t> expand(const std::vector<std::uint32_t>& refs, std::uint32_t own_slot, std::uint32_t group) const {
            std::vector<std::uint32_t> out;
            for (const auto r : refs) {
                const auto slot = (r >> 16) & 0xFF;
                const auto base = r & 0xFFFF07FFu;
                if (slot == own_slot) out.push_back(base | (group << 11));
                else if (slot < instances.size())
                    for (std::uint32_t j = 0; j < instances[slot]; ++j) out.push_back(base | (j << 11));
            }
            return out;
        }
    };

    static std::optional<NodeKey> node_key(std::uint32_t key) {
        const auto top = key >> 29;
        const auto slot = (key >> 16) & 0xFF;
        const auto group = (key >> 11) & 0x1F;
        const auto index = key & 0xFF;
        if (top == 0 || top == 4 || top == 5) return NodeKey{static_cast<std::uint8_t>(top), slot, group, index};
        if (top == 1) return NodeKey{1, slot, group, index | (key & 0x10000000u)};
        return std::nullopt;
    }
    static std::pair<std::int32_t, std::int32_t> swing(const MixMapTables& t, std::uint16_t word) {
        if ((word & 0x8000u) == 0) {
            const auto w = std::int32_t(word & 0x7FFFu);
            return {w, 32767 - t.mb_to_lin(-w)};
        }
        return {0, 32767 - t.mb_to_lin(static_cast<std::int16_t>(word))};
    }

    std::int32_t value(const Ref& ref, bool mb) const {
        switch (ref.kind) {
        case Ref::Kind::controller: return controllers_[ref.index].inputs[ref.input];
        case Ref::Kind::product: return mb ? products_[ref.index].mb : entries_[products_[ref.index].input].linear;
        case Ref::Kind::lookup: return mb ? lookups_[ref.index].mb : lookups_[ref.index].linear;
        case Ref::Kind::envelope: return mb ? envelopes_[ref.index].mb : envelopes_[ref.index].level;
        case Ref::Kind::sum: return sums_[ref.index].value;
        case Ref::Kind::output: return outputs_[ref.index].value;
        default: return 0;
        }
    }
    std::int32_t scale(const std::vector<Ref>& refs) const {
        auto acc = std::int32_t{32767};
        for (const auto& ref : refs) acc = mixmap_wrap_mul(value(ref, false), acc) >> 15;
        return acc;
    }

    static void step_envelope(const MixMapTables& t, Envelope& f, bool trig) {
        const auto [a_ms, d_ms, h_ms, r_ms] = f.ms;
        const auto [ca, cd, cr] = f.curves;
        const auto kind = f.kind;
        const auto progress = [](const Envelope& e, float span) {
            const float sp = span - e.t0, x = e.elapsed - e.t0;
            return sp > 0.0f ? x / sp : x;
        };
        const auto enter = [](Envelope& e, std::uint32_t stage, std::int32_t level) {
            e.elapsed = 0.0f; e.stage = stage; e.t0 = 0.0f; e.start = level;
        };
        const auto carry = [&t](Envelope& e, std::uint32_t stage, float from, float to) {
            e.stage = stage; e.start = e.level;
            const auto x = from < t.k_min_ramp ? to : ((from - e.elapsed) / from) * to;
            e.t0 = x; e.elapsed = x;
        };
        for (int iteration = 0; iteration < 16; ++iteration) {
            const auto stage = f.stage;
            if ((kind == 3 && stage > 3) || (kind != 3 && stage >= 4) || (kind == 0 && stage > 1)) {
                if (!(f.elapsed < r_ms)) {
                    f.elapsed = 0.0f; f.t0 = 0.0f; f.start = 0; f.stage = 0; f.level = 0; f.mb = 0;
                    return;
                }
                if (!trig || !f.retrigger) {
                    const auto c = t.curve01(cr, 1.0f - progress(f, r_ms));
                    const auto start = f.start;
                    f.level = kind == 0 ? start - mixmap_trunc(c * static_cast<float>(start))
                                        : start - mixmap_trunc((1.0f - c) * static_cast<float>(start));
                    return;
                }
                carry(f, 1, r_ms, a_ms);
                continue;
            }
            if (stage == 0) f.stage = 1;
            if (f.stage <= 1) {
                if (kind != 0 && f.gated && !trig) { carry(f, 4, a_ms, r_ms); continue; }
                if (f.elapsed < a_ms) {
                    if ((kind == 3 && !(a_ms > t.k_min_ramp)) || (kind != 3 && a_ms == 0.0f)) { f.level = 32767; return; }
                    const auto c = t.curve01(ca, progress(f, a_ms));
                    f.level = mixmap_trunc(c * static_cast<float>(32767 - f.start)) + f.start;
                    return;
                }
                enter(f, kind == 0 ? 4 : (kind == 1 ? 3 : 2), 32767);
                continue;
            }
            if (kind == 1 && stage == 3) {
                if ((!trig && f.gated) || (!f.gated && f.elapsed > h_ms)) { enter(f, 4, 32767); continue; }
                f.level = 32767;
                if (f.gated) f.elapsed = 0.0f;
                return;
            }
            if (kind == 3 && stage == 2) {
                if (!trig && f.gated) {
                    f.stage = 4;
                    const auto x = ((d_ms - f.elapsed) / d_ms) * r_ms;
                    f.start = f.level; f.t0 = x; f.elapsed = x;
                    continue;
                }
                if (!(f.elapsed > d_ms)) {
                    const auto c = t.curve01(cd, 1.0f - progress(f, d_ms));
                    f.level = mixmap_trunc((1.0f - c) * static_cast<float>(f.sustain - f.start)) + f.start;
                    return;
                }
                enter(f, 3, f.sustain);
                continue;
            }
            if (kind == 3 && stage == 3) {
                if ((!trig && f.gated) || (!f.gated && f.elapsed > h_ms)) { enter(f, 4, f.sustain); continue; }
                f.level = f.sustain;
                if (f.gated) f.elapsed = 0.0f;
                return;
            }
            return;
        }
    }

    void lookups_tick() {
        for (auto& lookup : lookups_) {
            if (mode_ != 0xFFFFFFFFu) {
                const auto found = std::find_if(lookup.variants.begin(), lookup.variants.end(), [this](const auto& v) { return v.mode == (mode_ & 0xF); });
                lookup.variant = found == lookup.variants.end() ? 0 : static_cast<std::size_t>(found - lookup.variants.begin());
            }
            auto& block = controllers_[lookup.controller].inputs;
            const auto as_float = [&block](std::size_t id) { return std::bit_cast<float>(static_cast<std::uint32_t>(block[id])); };
            if ((block[15] & 1) == 0) { lookup.mb = kMixMapSilentMb; lookup.linear = 0; lookup.angle = 0; lookup.doppler = 0; continue; }
            const auto& v = lookup.variants[lookup.variant];
            const auto distance = v.dist_sel == 0 ? as_float(1) : (v.dist_sel == 1 ? as_float(0) : -1.0f);
            const auto angle = static_cast<std::uint32_t>(v.angle_sel == 0 ? block[3] : (v.angle_sel == 1 ? block[2] : 0));
            lookup.angle = angle;
            const auto quadrant = (angle >> 14) & 3;
            const auto frac = static_cast<std::int32_t>(angle - 16384u * quadrant);
            const std::array<std::pair<std::size_t, std::size_t>, 4> directions{{{0,1},{1,2},{2,3},{3,0}}};
            const auto [d0, d1] = directions[quadrant];
            const auto curve = v.curves[quadrant];
            const auto [mn0u, mx0u] = v.ranges[d0]; const auto [mn1u, mx1u] = v.ranges[d1];
            const auto mn0 = static_cast<float>(mn0u), mx0 = static_cast<float>(mx0u), mn1 = static_cast<float>(mn1u), mx1 = static_cast<float>(mx1u);
            if (distance > mx0 && distance > mx1) { lookup.mb = kMixMapSilentMb; lookup.linear = 0; lookup.doppler = 0; continue; }
            const auto clamp = [](float x, float lo, float hi) { return std::min(hi, std::max(lo, x)); };
            const auto ratio = [](float x, float lo, float hi) { return hi != lo ? mixmap_trunc(((x - lo) / (hi - lo)) * 32767.0f) : 0; };
            const auto ca = tables_.shape(ratio(clamp(distance, mn0, mx0), mn0, mx0), curve);
            const auto cb = frac != 0 ? tables_.shape(ratio(clamp(distance, mn1, mx1), mn1, mx1), curve) : 32767;
            const auto w = std::bit_cast<std::int32_t>(std::uint32_t(frac) << 1);
            lookup.linear = mixmap_wrap_add((mixmap_wrap_mul(mixmap_wrap_sub(32767, w), ca) >> 15), mixmap_wrap_mul(w, cb) >> 15);
            lookup.mb = tables_.lin_to_mb(lookup.linear);
            const auto c = v.doppler;
            if (c == 0) continue;
            const bool skater = v.dist_sel == 1;
            const std::uint32_t reset_flag = skater ? 0x80000000u : 0x40000000u;
            const auto speed = as_float(skater ? 13 : 14);
            const auto flags = static_cast<std::uint32_t>(block[15]);
            std::int32_t target{};
            if (flags & reset_flag) block[15] = static_cast<std::int32_t>(flags & ~reset_flag);
            else {
                auto span = speed + static_cast<float>(c);
                if (!(span > 0.0f)) span = static_cast<float>(c);
                target = tables_.ratio_to_cents(static_cast<float>(c) / span);
            }
            const auto delta = static_cast<float>(static_cast<std::int64_t>(target) - lookup.doppler) * -0.2f;
            lookup.doppler = mixmap_wrap_sub(lookup.doppler, mixmap_trunc(delta));
        }
    }

    void envelopes_tick() {
        for (auto& f : envelopes_) {
            const bool trigger = value(f.trigger, false) != 0;
            if (f.stage == 0 && !trigger) {
                f.elapsed = 0.0f; f.start = 0; f.t0 = 0.0f; f.stage = 0; f.level = 0;
                f.mb = f.linear ? kMixMapSilentMb : 0;
                continue;
            }
            f.elapsed += dt_ms_;
            if (f.kind == 0 || f.kind == 1 || f.kind == 3) step_envelope(tables_, f, trigger);
            if (f.linear) f.mb = tables_.lin_to_mb(f.level);
            else {
                const auto scaled = mixmap_wrap_mul(f.level, f.depth) >> 15;
                f.mb = f.boost ? mixmap_wrap_add(f.offset, tables_.lin_to_mb(mixmap_wrap_add(mixmap_wrap_sub(scaled, f.depth), 32767)))
                               : tables_.lin_to_mb(mixmap_wrap_sub(32767, scaled));
            }
            if (!f.refs.empty()) {
                const auto acc = scale(f.refs);
                f.mb = f.linear ? tables_.lin_to_mb(mixmap_wrap_mul(tables_.mb_to_lin(f.mb), acc) >> 15)
                                : mixmap_wrap_mul(f.mb, acc) >> 15;
            }
        }
    }

    void write_outputs() {
        const auto put = [](std::array<std::uint32_t, 16>& block, std::uint32_t id, std::int32_t value) {
            const auto word = (id >> 1) & 15;
            const auto shift = (id & 1) ? 16u : 0u;
            const auto mask = 0xFFFFu << shift;
            block[word] = (block[word] & ~mask) | ((static_cast<std::uint32_t>(value) & 0xFFFFu) << shift);
        };
        for (const auto& e : outputs_) {
            auto& block = controllers_[e.dest].outputs;
            if ((block[mixmap_keys::ENABLE_WORD] & 1) == 0) {
                if (!e.outs.empty()) put(block, e.outs.front().id, e.kind == 1 ? 0 : (e.kind == 2 ? 25000 : kMixMapSilentMb));
                continue;
            }
            for (const auto& o : e.outs) {
                const auto v = mixmap_wrap_add(e.value, o.offset);
                std::int32_t output{};
                if (o.special < e.special.size()) {
                    const auto& b = lookups_[e.special[o.special]];
                    if (o.raw_angle) { put(block, o.id, static_cast<std::int32_t>(b.angle & 0xFFFF)); continue; }
                    switch (e.kind) {
                    case 0: case 4: output = tables_.mb_to_lin(std::clamp(mixmap_wrap_add(b.mb, v), kMixMapSilentMb, 0)); break;
                    case 1: { const auto x = mixmap_wrap_add(b.doppler, v); output = x > 2400 ? 2400 : (x < -4800 ? 0 : x); break; }
                    case 2: output = std::clamp(v, kMixMapSilentMb, 0); break;
                    default: output = e.value; break;
                    }
                } else {
                    switch (e.kind) {
                    case 0: case 4: output = tables_.mb_to_lin(std::clamp(v, kMixMapSilentMb, 0)); break;
                    case 1: output = std::clamp(v, -4800, 2400); break;
                    case 2: output = mixmap_trunc(tables_.cents_ratio(std::clamp(v, kMixMapSilentMb, 0)) * 25000.0f); break;
                    default: output = std::clamp(v, 0, 25000); break;
                    }
                }
                put(block, o.id, output);
            }
        }
    }

    void evaluate(float dt) {
        dt_ms_ = dt * 1000.0f;
        for (const auto i : order_) {
            const auto raw = value(entries_[i].source, false);
            const auto linear = tables_.shape(raw, (entries_[i].key >> 24) & 0xF);
            entries_[i].linear = linear;
            entries_[i].mb = tables_.lin_to_mb(linear);
        }
        for (auto& p : products_) {
            const auto linear = entries_[p.input].linear;
            const auto x = mixmap_wrap_sub(32767, mixmap_wrap_mul(mixmap_wrap_sub(32767, linear), p.depth) >> 15);
            const auto mb = mixmap_wrap_add(p.offset, tables_.lin_to_mb(x));
            p.mb = mixmap_wrap_mul(scale(p.refs), mb) >> 15;
        }
        lookups_tick();
        envelopes_tick();
        for (auto& c : sums_) {
            std::int32_t v = 0;
            for (const auto& ref : c.refs) v = mixmap_wrap_add(v, value(ref, true));
            c.value = std::clamp(v, c.min, c.max);
        }
        for (auto& e : outputs_) {
            if ((controllers_[e.dest].outputs[mixmap_keys::ENABLE_WORD] & 1) == 0) e.value = kMixMapSilentMb;
            else { e.value = e.base; for (const auto& ref : e.refs) e.value = mixmap_wrap_add(e.value, value(ref, true)); }
        }
        write_outputs();
        ++ticks_;
    }

public:
    explicit MixMapRuntime(const MixMapFile& file, const std::vector<std::size_t>& instances = std::vector<std::size_t>(mixmap_keys::RETAIL_INSTANCES.begin(), mixmap_keys::RETAIL_INSTANCES.end())) {
        Builder b{instances, controllers_, by_key_};
        std::map<NodeKey, NodeRef> nodes;
        std::unordered_map<std::uint32_t, std::size_t> entry_at;
        std::vector<std::vector<std::uint32_t>> product_refs, sum_refs;
        std::vector<std::pair<std::uint32_t, std::vector<std::uint32_t>>> envelope_refs;
        std::vector<std::pair<std::vector<std::uint32_t>, std::vector<std::uint32_t>>> output_refs;
        const auto count = [&instances](std::size_t slot) -> std::uint32_t { return slot < instances.size() ? static_cast<std::uint32_t>(instances[slot]) : 0; };

        for (const auto& maybe_section : file.slots) if (maybe_section) {
            const auto& sec = *maybe_section;
            const auto slot = static_cast<std::uint32_t>(sec.slot);
            for (std::uint32_t group = 0; group < count(sec.slot); ++group) {
                for (std::size_t k = 0; k < sec.products.size(); ++k) {
                    const auto& rec = sec.products[k];
                    const auto key = (rec.input & 0xFFFF07FFu) | (group << 11);
                    auto [it, inserted] = entry_at.emplace(key, entries_.size());
                    if (inserted) entries_.push_back({key, {}, 32767, 0});
                    const auto [offset, depth] = swing(tables_, rec.swing);
                    product_refs.push_back(b.expand(rec.refs, (rec.input >> 16) & 0xFF, group));
                    products_.push_back({it->second, offset, depth, {}, 0});
                    nodes[{0, slot, group, static_cast<std::uint32_t>(k)}] = {0, products_.size() - 1};
                }
                for (std::size_t k = 0; k < sec.lookups.size(); ++k) {
                    const auto& rec = sec.lookups[k];
                    const auto ctl = b.controller(0x60000000u | (group << 11) | (rec.ctl & 0x1FFFFFFFu));
                    lookups_.push_back({rec.variants, 0, ctl, 0, 0, 32767, 0});
                    nodes[{4, slot, group, static_cast<std::uint32_t>(k)}] = {4, lookups_.size() - 1};
                }
                for (std::size_t k = 0; k < sec.envelopes.size(); ++k) {
                    const auto& rec = sec.envelopes[k];
                    const auto [offset, depth] = swing(tables_, rec.swing);
                    const bool short_kind = rec.kind <= 2;
                    const std::array<std::uint32_t, 4> frames{
                        short_kind ? std::max(1u, rec.attack.first) : rec.attack.first,
                        rec.decay.first,
                        rec.kind == 1 ? std::max(1u, rec.hold) : rec.hold,
                        short_kind ? std::max(1u, rec.release.first) : rec.release.first};
                    envelope_refs.emplace_back(rec.trigger | (group << 11), b.expand(rec.refs, (rec.word0 >> 16) & 0xFF, group));
                    Envelope env;
                    env.kind = rec.kind; env.gated = rec.gated; env.linear = rec.linear; env.retrigger = rec.retrigger;
                    env.boost = static_cast<std::int16_t>(rec.swing) > 0;
                    env.curves = {rec.attack.second, rec.decay.second, rec.release.second};
                    env.sustain = rec.sustain; env.offset = offset; env.depth = depth;
                    for (std::size_t q = 0; q < 4; ++q) env.ms[q] = static_cast<float>(frames[q]) * tables_.k_frame_ms;
                    envelopes_.push_back(std::move(env));
                    nodes[{5, slot, group, static_cast<std::uint32_t>(k)}] = {5, envelopes_.size() - 1};
                }
            }
        }
        for (const auto& maybe_section : file.slots) if (maybe_section) {
            const auto& sec = *maybe_section;
            const auto slot = static_cast<std::uint32_t>(sec.slot);
            for (std::uint32_t group = 0; group < count(sec.slot); ++group) {
                for (std::size_t k = 0; k < sec.sums.size(); ++k) {
                    const auto& rec = sec.sums[k];
                    sum_refs.push_back(b.expand(rec.refs, slot, group));
                    sums_.push_back({rec.min, rec.max, {}, 0});
                    nodes[{1, slot, group, static_cast<std::uint32_t>(k) | 0x10000000u}] = {1, sums_.size() - 1};
                }
                for (std::size_t k = 0; k < sec.outputs.size(); ++k) {
                    const auto& rec = sec.outputs[k];
                    std::size_t special_count = 0;
                    while (special_count < rec.refs.size() && (rec.refs[special_count] >> 29) == 4) ++special_count;
                    std::vector<std::uint32_t> special;
                    special.reserve(special_count);
                    for (std::size_t q = 0; q < special_count; ++q) special.push_back((rec.refs[q] & 0xFFFF07FFu) | (group << 11));
                    const auto dest = b.controller(rec.dest | (group << 11));
                    if (!controllers_[dest].has_outputs) {
                        controllers_[dest].has_outputs = true;
                        controllers_[dest].outputs[mixmap_keys::ENABLE_WORD] = 1;
                    }
                    std::vector<std::uint32_t> rest(rec.refs.begin() + static_cast<std::ptrdiff_t>(special_count), rec.refs.end());
                    output_refs.emplace_back(std::move(special), b.expand(rest, slot, group));
                    outputs_.push_back({rec.kind, rec.base, dest, {}, rec.outs, {}, kMixMapSilentMb});
                    nodes[{1, slot, group, static_cast<std::uint32_t>(k)}] = {2, outputs_.size() - 1};
                }
            }
        }
        auto resolve = [&](std::uint32_t key) -> Ref {
            const auto top = key >> 29;
            if (top == 2 || top == 3) return {Ref::Kind::controller, b.controller(key), static_cast<std::size_t>(key & 0xF)};
            const auto nk = node_key(key);
            if (!nk) return {};
            const auto it = nodes.find(*nk);
            if (it == nodes.end()) return {};
            switch (it->second.kind) {
            case 0: return {Ref::Kind::product, it->second.index, 0};
            case 1: return {Ref::Kind::sum, it->second.index, 0};
            case 2: return {Ref::Kind::output, it->second.index, 0};
            case 4: return {Ref::Kind::lookup, it->second.index, 0};
            case 5: return {Ref::Kind::envelope, it->second.index, 0};
            default: return {};
            }
        };
        for (auto& entry : entries_) entry.source = resolve(entry.key);
        for (std::size_t i = 0; i < products_.size(); ++i)
            for (const auto ref : product_refs[i]) products_[i].refs.push_back(resolve(ref));
        for (std::size_t i = 0; i < envelopes_.size(); ++i) {
            envelopes_[i].trigger = resolve(envelope_refs[i].first);
            for (const auto ref : envelope_refs[i].second) envelopes_[i].refs.push_back(resolve(ref));
        }
        for (std::size_t i = 0; i < sums_.size(); ++i)
            for (const auto ref : sum_refs[i]) sums_[i].refs.push_back(resolve(ref));
        for (std::size_t i = 0; i < outputs_.size(); ++i) {
            for (const auto key : output_refs[i].first) {
                const auto ref = resolve(key);
                if (ref.kind == Ref::Kind::lookup) outputs_[i].special.push_back(ref.index);
            }
            for (const auto key : output_refs[i].second) outputs_[i].refs.push_back(resolve(key));
        }
        order_.resize(entries_.size());
        for (std::size_t i = 0; i < entries_.size(); ++i) order_[i] = i;
        std::stable_sort(order_.begin(), order_.end(), [this](std::size_t a, std::size_t b) {
            return ((entries_[a].key >> 24) & 0xF) < ((entries_[b].key >> 24) & 0xF);
        });
    }

    void tick(float dt) {
        saved_.clear();
        for (const auto index : holding_) {
            auto& c = controllers_[index];
            if (c.held_set == 0) continue;
            saved_.emplace_back(index, c.held_set, c.inputs);
            for (std::size_t id = 0; id < 16; ++id)
                if (c.held_set & (1u << id)) c.inputs[id] = std::max(c.inputs[id], c.held[id]);
            c.held_set = 0;
        }
        evaluate(dt);
        for (const auto& [index, set, inputs] : saved_) {
            auto& c = controllers_[index];
            for (std::size_t id = 0; id < 16; ++id) if (set & (1u << id)) c.inputs[id] = inputs[id];
        }
    }

    static MixMapRuntime from_bytes(std::span<const std::uint8_t> bytes) { return MixMapRuntime(MixMapFile::parse(bytes)); }
    const MixMapTables& tables() const { return tables_; }
    std::array<std::size_t, 6> counts() const { return {entries_.size(), products_.size(), lookups_.size(), envelopes_.size(), sums_.size(), outputs_.size()}; }
    std::size_t controller_count() const { return controllers_.size(); }
    std::size_t output_blocks() const { return std::count_if(controllers_.begin(), controllers_.end(), [](const auto& c) { return c.has_outputs; }); }
    std::uint64_t ticks() const { return ticks_; }
    std::uint32_t mode() const { return mode_; }
    void set_mode(std::uint32_t mode) { mode_ = mode; }
    bool has_controller(std::uint32_t key) const { return by_key_.contains(key & mixmap_keys::KEY_MASK); }
    void set_input(std::uint32_t key, std::size_t id, std::int32_t value) {
        const auto it = by_key_.find(key & mixmap_keys::KEY_MASK);
        if (it == by_key_.end() || id >= 16) return;
        auto& c = controllers_[it->second]; c.inputs[id] = value;
        const auto bit = static_cast<std::uint16_t>(1u << id);
        if (c.hold & bit) { c.held[id] = (c.held_set & bit) ? std::max(c.held[id], value) : value; c.held_set |= bit; }
    }
    bool hold_input(std::uint32_t key, std::size_t id) {
        const auto it = by_key_.find(key & mixmap_keys::KEY_MASK);
        if (it == by_key_.end() || id >= 16) return false;
        auto& c = controllers_[it->second]; c.hold |= static_cast<std::uint16_t>(1u << id);
        if (std::find(holding_.begin(), holding_.end(), it->second) == holding_.end()) holding_.push_back(it->second);
        return true;
    }
    void set_input_f32(std::uint32_t key, std::size_t id, float value) { set_input(key, id, std::bit_cast<std::int32_t>(value)); }
    std::int32_t input(std::uint32_t key, std::size_t id) const {
        const auto it = by_key_.find(key & mixmap_keys::KEY_MASK);
        return it != by_key_.end() && id < 16 ? controllers_[it->second].inputs[id] : 0;
    }
    void set_enabled(std::uint32_t key, bool enabled) {
        const auto it = by_key_.find(key & mixmap_keys::KEY_MASK);
        if (it == by_key_.end()) return;
        auto& word = controllers_[it->second].outputs[mixmap_keys::ENABLE_WORD];
        word = (word & ~1u) | static_cast<std::uint32_t>(enabled);
    }
    // Diagnostics: the node tree feeding output `id` of controller `key`, with the values of the last tick.
    std::string explain(std::uint32_t key, std::size_t id, int depth = 5) const {
        std::ostringstream s;
        const auto it = by_key_.find(key & mixmap_keys::KEY_MASK);
        if (it == by_key_.end()) return "no controller";
        const auto ref_name = [&](const Ref& r) -> std::string {
            std::ostringstream n;
            switch (r.kind) {
            case Ref::Kind::controller: n << "ctl " << std::hex << controllers_[r.index].key << std::dec << " in" << r.input << '=' << controllers_[r.index].inputs[r.input]; break;
            case Ref::Kind::product: { const auto& p = products_[r.index]; const auto& e = entries_[p.input];
                n << "product#" << r.index << " mb=" << p.mb << " entry " << std::hex << e.key << std::dec << " linear=" << e.linear; break; }
            case Ref::Kind::lookup: n << "lookup#" << r.index << " mb=" << lookups_[r.index].mb << " linear=" << lookups_[r.index].linear; break;
            case Ref::Kind::envelope: { const auto& f = envelopes_[r.index];
                n << "envelope#" << r.index << " kind=" << f.kind << " stage=" << f.stage << " level=" << f.level << " mb=" << f.mb
                  << " adhr_ms=" << f.ms[0] << '/' << f.ms[1] << '/' << f.ms[2] << '/' << f.ms[3] << " gated=" << f.gated
                  << " linear=" << f.linear << " retrigger=" << f.retrigger << " curves=" << f.curves[0] << ',' << f.curves[1] << ',' << f.curves[2]
                  << " depth=" << f.depth << " offset=" << f.offset; break; }
            case Ref::Kind::sum: n << "sum#" << r.index << " value=" << sums_[r.index].value << " [" << sums_[r.index].min << ',' << sums_[r.index].max << ']'; break;
            case Ref::Kind::output: n << "output#" << r.index << " value=" << outputs_[r.index].value; break;
            default: n << "missing"; break;
            }
            return n.str();
        };
        std::function<void(const Ref&, int)> walk = [&](const Ref& r, int d) {
            s << std::string(static_cast<std::size_t>(2 * (6 - d)), ' ') << ref_name(r) << '\n';
            if (d <= 0) return;
            const std::vector<Ref>* kids = nullptr;
            if (r.kind == Ref::Kind::product) { const auto& p = products_[r.index]; walk(entries_[p.input].source, d - 1); kids = &p.refs; }
            else if (r.kind == Ref::Kind::envelope) { walk(envelopes_[r.index].trigger, d - 1); kids = &envelopes_[r.index].refs; }
            else if (r.kind == Ref::Kind::sum) kids = &sums_[r.index].refs;
            else if (r.kind == Ref::Kind::output) kids = &outputs_[r.index].refs;
            if (kids) for (const auto& k : *kids) walk(k, d - 1);
        };
        for (std::size_t e = 0; e < outputs_.size(); ++e) {
            const auto& o = outputs_[e];
            if (o.dest != it->second) continue;
            for (const auto& w : o.outs) if (w.id == id) {
                s << "output#" << e << " kind=" << o.kind << " base=" << o.base << " value=" << o.value << " enabled=" << (controllers_[o.dest].outputs[mixmap_keys::ENABLE_WORD] & 1) << '\n';
                for (const auto& r : o.refs) walk(r, depth);
            }
        }
        return s.str();
    }
    std::int32_t half(std::uint32_t key, std::size_t id) const {
        const auto it = by_key_.find(key & mixmap_keys::KEY_MASK);
        if (it == by_key_.end()) return 0;
        const auto word = static_cast<std::int32_t>(controllers_[it->second].outputs[(id >> 1) & 15]);
        return id & 1 ? word >> 16 : word;
    }
    std::int32_t level(std::uint32_t key, std::size_t id) const { return half(key, id) & 0x7FFF; }
    std::int32_t filter_hz(std::uint32_t key, std::size_t id) const { return level(key, id); }
    std::int32_t raw(std::uint32_t key, std::size_t id) const { return half(key, id) & 0xFFFF; }
    std::int32_t pitch_4096(std::uint32_t key, std::size_t id) const { return tables_.pitch_4096(static_cast<std::int16_t>(half(key, id))); }
};

} // namespace skate3::viewer::audio
