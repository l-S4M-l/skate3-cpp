#pragma once
// EA PathFinder ("PATH" 5.03, magic PFDx) music project reader: data/audio/music/{world,game,ipod}.mpf.
//
// RECOVERED (TU3 PATH_addmapfile 82956DD0, PATHI_getnode / PATHI_nextnode 82957CA0 / PATHI_getevent; layout
// verified on all three retail files, research/SOUND_PROGRESS.md "Music"): big-endian, 0x48-byte header
//   0x0C u8 projectID, numTracks, numSections, numEvents, numRouters, numNamedVars, u16 numNodes
//   0x14.. u32 offsets: nodeOffsets, nodeData, eventOffsets, eventData, namedVars, nodeRouters, trackOffsets,
//          trackInfos, sampleOffsets; 0x38 mapFileLength.
// nodeOffsets: numNodes u16, node address = value * 4. A node is 4 words + numBranches x {i8 min, i8 max, u16 dst}:
//   word0 bits 0-4 repeat, 5-10 section, 11-15 track, 16-31 index (1-based sample; 0 = start marker, 0xFFFF = end)
//   word1 bits 0-7 bars, 8-11 beats, 12-14 controller, 15-19 numBranches, 20-31 router
// Branch rule (PATHI_nextnode): the first branch whose signed [min, max] holds the track controller (0..127), else the
// branch whose range is nearest; no branches = the track stops. sampleOffsets: {u32 snsOffset128, u32 durationMs}
// per sample (node index k plays sample k). namedVars: {char name[16], i32 value}.
// Song selection (BRANCHTO with variable operands): the n-th (1-based) start marker of section s.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace skate3::viewer::audio {

struct MpfBranch { std::int8_t min{}, max{}; std::uint16_t dst{}; };
struct MpfNode {
    std::uint16_t index{};   // 1-based sample, 0 start marker, 0xFFFF end marker
    std::uint8_t section{}, track{}, repeat{}, controller{};
    std::vector<MpfBranch> branches;
    bool start() const { return index == 0; }
    bool end() const { return index == 0xFFFF; }
};
struct MpfSample { std::uint32_t sns_offset{}, duration_ms{}; };

class MpfProject {
public:
    static MpfProject parse(std::span<const std::uint8_t> d) {
        MpfProject p;
        const auto u8 = [&](std::size_t o) { if (o >= d.size()) throw std::runtime_error("mpf: truncated"); return d[o]; };
        const auto u16 = [&](std::size_t o) { return static_cast<std::uint16_t>((u8(o) << 8) | u8(o + 1)); };
        const auto u32 = [&](std::size_t o) { return (std::uint32_t(u16(o)) << 16) | u16(o + 2); };
        if (d.size() < 0x48 || std::memcmp(d.data(), "PFDx", 4) != 0) throw std::runtime_error("mpf: not a PathFinder project");
        if (d[4] != 5) throw std::runtime_error("mpf: unsupported PathFinder version");
        p.project_id_ = u8(0x0C);
        const auto num_nodes = u16(0x12);
        const auto node_offsets = u32(0x14), sample_offsets = u32(0x34), map_length = u32(0x38);
        const auto named_vars = u32(0x24), routers = u32(0x28);
        p.nodes_.reserve(num_nodes);
        for (std::size_t i = 0; i < num_nodes; ++i) {
            const std::size_t at = std::size_t(u16(node_offsets + 2 * i)) * 4;
            const auto w0 = u32(at), w1 = u32(at + 4);
            MpfNode n;
            n.repeat = static_cast<std::uint8_t>(w0 & 0x1F);
            n.section = static_cast<std::uint8_t>((w0 >> 5) & 0x3F);
            n.track = static_cast<std::uint8_t>((w0 >> 11) & 0x1F);
            n.index = static_cast<std::uint16_t>(w0 >> 16);
            n.controller = static_cast<std::uint8_t>((w1 >> 12) & 0x7);
            const auto branches = (w1 >> 15) & 0x1F;
            for (std::size_t b = 0; b < branches; ++b) {
                const auto o = at + 16 + 4 * b;
                n.branches.push_back({static_cast<std::int8_t>(u8(o)), static_cast<std::int8_t>(u8(o + 1)), u16(o + 2)});
            }
            p.nodes_.push_back(std::move(n));
        }
        if (map_length > d.size() || sample_offsets > map_length) throw std::runtime_error("mpf: bad sample table");
        for (std::size_t o = sample_offsets; o + 8 <= map_length; o += 8) p.samples_.push_back({u32(o), u32(o + 4)});
        for (std::size_t o = named_vars; o + 20 <= routers && o + 20 <= d.size(); o += 20) {
            std::string name(reinterpret_cast<const char*>(d.data() + o), 16);
            name.resize(std::strlen(name.c_str()));
            p.vars_.push_back({name, static_cast<std::int32_t>(u32(o + 16))});
        }
        for (const auto& n : p.nodes_) {
            // 0xFFFE = random decision controller, 0xFFFD = posts the event of word 3 (no sample; game.mpf only, one in the intro of each
            // race song: raceoverlay := 0..7). ==== career story ==== 0xFFFC (game.mpf
            // only: the last node of each race song body, before its 0xFFFE jump back into the body): no sample, a plain hop
            // (INFERRED from the data: one branch, no sample offset).
            if (!n.end() && n.index != 0 && n.index < 0xFFFC && n.index > p.samples_.size()) throw std::runtime_error("mpf: node sample out of range");
            // world.mpf end markers carry one branch to 0xFFFF (no node).
            for (const auto& b : n.branches) if (b.dst >= p.nodes_.size() && b.dst != 0xFFFF) throw std::runtime_error("mpf: branch out of range");
        }
        return p;
    }
    std::uint8_t project_id() const { return project_id_; }
    const std::vector<MpfNode>& nodes() const { return nodes_; }
    const std::vector<MpfSample>& samples() const { return samples_; }
    struct Var { std::string name; std::int32_t value{}; };
    const std::vector<Var>& vars() const { return vars_; }
    // The n-th (1-based) start marker of `section` (BRANCHTO with a variable operand).
    std::optional<std::uint16_t> nth_start(std::uint8_t section, std::uint32_t n) const {
        std::uint32_t seen = 0;
        for (std::size_t i = 0; i < nodes_.size(); ++i)
            if (nodes_[i].start() && nodes_[i].section == section && ++seen == n) return static_cast<std::uint16_t>(i);
        return std::nullopt;
    }
    std::uint32_t starts(std::uint8_t section) const {
        return static_cast<std::uint32_t>(std::count_if(nodes_.begin(), nodes_.end(), [&](const MpfNode& n) { return n.start() && n.section == section; }));
    }
    // PATHI_nextnode: nullopt = no branches (the track stops).
    std::optional<std::uint16_t> next(std::uint16_t node, int controller) const {
        const auto& b = nodes_.at(node).branches;
        if (b.empty()) return std::nullopt;
        for (const auto& x : b) if (x.min <= controller && controller <= x.max) return x.dst;
        const auto distance = [&](const MpfBranch& x) { return controller < x.min ? x.min - controller : controller - x.max; };
        return std::min_element(b.begin(), b.end(), [&](const auto& l, const auto& r) { return distance(l) < distance(r); })->dst;
    }
private:
    std::uint8_t project_id_{};
    std::vector<MpfNode> nodes_;
    std::vector<MpfSample> samples_;
    std::vector<Var> vars_;
};

} // namespace skate3::viewer::audio
