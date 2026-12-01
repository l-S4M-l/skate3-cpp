// SPDX-License-Identifier: GPL-3.0-only
// Feeds the original trick display from the graph skater's published ScoringTrick names.
// VERIFIED: names come from the stock graphs (motion.score_packet), base points / labels from the VLT trick records
// (private/hud-data/tricks.csv). PROVISIONAL (HOST): sequence accumulation, the idle timeout that closes a sequence, the line
// score/timer and the multiplier (always 1): the native collector (repetition, DuplicateTrickPenalty, tuning graphs) is not traced.
#pragma once
#include "graph_skater.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/trick_display.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace skate3::viewer::graph_skater {

struct TrickRecord { std::string identifier, display_name; int points{}; float min_time{}; };

class TrickFeed {
public:
    // Loads tricks.csv; returns false when the table is unavailable (the display then stays hidden).
    bool load(const std::filesystem::path& csv) {
        skate3::io::ifstream in(csv, std::ios::binary);
        if (!in) return false;
        std::string text((std::istreambuf_iterator<char>(in)), {});
        if (text.size() >= 3 && text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
        std::vector<std::string> row;
        std::string cell;
        bool quoted = false, first = true;
        const auto finish_row = [&] {
            row.push_back(std::move(cell)); cell.clear();
            if (!first && row.size() >= 11) {
                TrickRecord r;
                r.identifier = row[2]; r.display_name = row[3];
                r.points = std::atoi(row[6].c_str()); r.min_time = static_cast<float>(std::atof(row[8].c_str()));
                if (!r.identifier.empty()) records_.emplace(anim::encode_name(r.identifier), std::move(r));
            }
            first = false; row.clear();
        };
        for (std::size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            if (quoted) {
                if (c == '"') { if (i + 1 < text.size() && text[i + 1] == '"') { cell += '"'; ++i; } else quoted = false; }
                else cell += c;
            } else if (c == '"') quoted = true;
            else if (c == ',') { row.push_back(std::move(cell)); cell.clear(); }
            else if (c == '\n') { if (!cell.empty() && cell.back() == '\r') cell.pop_back(); finish_row(); }
            else cell += c;
        }
        if (!cell.empty() || !row.empty()) finish_row();
        return !records_.empty();
    }
    bool loaded() const { return !records_.empty(); }
    const TrickRecord* find(const anim::AttributeName& encoded) const { const auto it = records_.find(encoded); return it == records_.end() ? nullptr : &it->second; }
    const TrickRecord* current() const { return current_; } // the trick on display (its identifier is the scoring_trick name)
    const std::string& last_log() const { return log_; }

    // One fixed tick (dt seconds). Returns true when the display input changed.
    bool tick(const TickOutput& out, double dt, assets::TrickDisplayInput& input, assets::TrickDisplayEvents& events) {
        events = {};
        log_.clear();
        const TrickRecord* now = nullptr;
        if (out.score_trick) {
            const auto it = records_.find(*out.score_trick);
            if (it != records_.end()) now = &it->second;
            else if (out.score_flags & 0x01000000u) log_ = "SCORING_TRICK published a name that is not a VLT trick identifier";
        }
        bool changed = false;
        if (now && (!current_ || current_ != now)) {
            sequence_ += now->points;
            idle_ = 0.0;
            events.new_trick = true;
            current_ = now;
            active_ = true;
            changed = true;
            log_ = "TRICK " + now->identifier + " (" + now->display_name + ") +" + std::to_string(now->points);
        } else if (now) idle_ = 0.0;
        else if (active_) {
            idle_ += dt;
            if (idle_ >= kCloseAfter) { // HOST timeout: the native sequence/line lifecycle is not recovered
                active_ = false; current_ = nullptr; sequence_ = 0; events.close_tricks = true; changed = true;
            }
        }
        if (changed || input.available != active_) {
            input.available = active_;
            input.sequence_score = sequence_;
            input.line_score = sequence_;
            input.multiplier = 1.f;
            input.clean = true;
            if (current_) input.localized_trick_name = current_->display_name;
            changed = true;
        }
        if (!now && !current_) current_ = nullptr;
        return changed;
    }

private:
    static constexpr double kCloseAfter = 2.0;
    std::map<anim::AttributeName, TrickRecord> records_;
    const TrickRecord* current_{};
    int sequence_{};
    double idle_{};
    bool active_{};
    std::string log_;
};

} // namespace skate3::viewer::graph_skater
