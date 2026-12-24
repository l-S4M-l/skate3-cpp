#pragma once
// HOST diagnostic (research/PHYSICS_PARITY.md): the board's body words around the engine step, against a TU3 blocks recording.
//   --tu3-words OUT   one record per tick: the seven bodies before and after DeckLab::tick, the queued forces, the truck targets and
//                     the board's contacts (tools/recomp_trace_mod/tu3_words.py reads it)
//   --tu3-force IN    after every step the bodies become TU3's of that tick (tu3_words.py make), so CE's error never accumulates:
//                     what a record shows is one tick's error. With --tu3-force-pre the bodies going INTO the step are TU3's too
//                     (accumulators included, CE's own queue dropped): the step alone.
#include "skate3/deck_lab.hpp"
#include "skate3/io/long_path.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace skate3::viewer::tu3_words {
using Lab = research::DeckLab;
using Bodies = std::array<std::array<std::uint32_t, 44>, 7>;

class Probe {
public:
    bool force_pre = false;
    void open(const std::string& path) {
        out_.open(path, std::ios::binary);
        if (!out_) throw std::runtime_error("--tu3-words: cannot write " + path);
    }
    // u32 first lab tick, u32 count, then per tick the bodies before the step (phase 6) and after it (phase 0).
    void load(const std::string& path) {
        skate3::io::ifstream in(path, std::ios::binary);
        std::uint32_t head[2]{};
        if (!in.read(reinterpret_cast<char*>(head), sizeof head)) throw std::runtime_error("--tu3-force: cannot read " + path);
        first_ = head[0];
        ticks_.resize(head[1]);
        if (!in.read(reinterpret_cast<char*>(ticks_.data()), static_cast<std::streamsize>(ticks_.size() * sizeof ticks_[0])))
            throw std::runtime_error("--tu3-force: short file " + path);
    }
    bool on() const { return out_.is_open() || !ticks_.empty(); }
    void before(Lab& lab, std::uint32_t state, std::array<float, 2> trucks) {
        if (!on() || !lab.full_board()) return;
        tick_ = lab.ticks();
        if (out_.is_open()) {
            put(static_cast<std::uint32_t>(tick_)), put(state), put(trucks), bodies(lab);
            put(static_cast<std::uint32_t>(lab.forces().size()));
            for (const auto& q : lab.forces()) {
                put(q.tag);
                put(std::array<float, 6>{q.force_world.x, q.force_world.y, q.force_world.z, q.point_body.x, q.point_body.y, q.point_body.z});
            }
        }
        if (force_pre)
            if (const auto* t = at(tick_)) set(lab, (*t)[0]), lab.clear_forces();
    }
    void after(Lab& lab) {
        if (!on() || !lab.full_board()) return;
        if (out_.is_open()) {
            bodies(lab);
            std::uint32_t n = 0;
            for (const auto& c : lab.last_contacts()) n += c.body_a < 7 ? 1u : 0u;
            put(n);
            for (const auto& c : lab.last_contacts())
                if (c.body_a < 7) put(static_cast<std::uint32_t>(c.body_a)), put(c);
            std::array<std::array<std::uint32_t, 16>, 24> parts{}; // the skater's: quaternion, position, linear and angular velocity
#if defined(SKATE3_HAS_SKATER_DRIVES)
            if (const auto* actor = lab.skater())
                for (std::size_t i = 0; i < 24; ++i) std::copy_n(actor->state.parts[i].body.begin(), 16, parts[i].begin());
#endif
            put(parts);
            out_.flush();
        }
        if (const auto* t = at(tick_)) set(lab, (*t)[1]);
    }

private:
    template <class T> void put(const T& v) { out_.write(reinterpret_cast<const char*>(&v), sizeof v); }
    void put(const research::DeckLab::ContactDebug& c) {
        put(std::array<float, 9>{c.a.x, c.a.y, c.a.z, c.b.x, c.b.y, c.b.z, c.normal.x, c.normal.y, c.normal.z});
    }
    void bodies(Lab& lab) {
        for (std::size_t i = 0; i < 7; ++i) put(lab.board_body(i));
    }
    const std::array<Bodies, 2>* at(std::uint64_t tick) const {
        return tick >= first_ && tick - first_ < ticks_.size() ? &ticks_[tick - first_] : nullptr;
    }
    // Everything but the words that name CE's own objects (id 7, vector pads, the flags 35).
    static void set(Lab& lab, const Bodies& from) {
        for (std::size_t i = 0; i < 7; ++i) {
            auto& b = lab.board_body(i);
            for (std::size_t w = 0; w < 44; ++w)
                if (w != 7 && w != 11 && w != 15 && w != 19 && w != 23 && w != 27 && w != 31 && w != 35 && w != 39) b[w] = from[i][w];
        }
    }
    skate3::io::ofstream out_;
    std::uint64_t first_ = 0, tick_ = 0;
    std::vector<std::array<Bodies, 2>> ticks_;
};
} // namespace skate3::viewer::tu3_words
