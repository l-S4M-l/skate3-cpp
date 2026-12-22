// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// TU3's cChallengePresentationDirector (StartPresentation 82DBACA0, the event loop 82DBADE8, per frame 82DBA778;
// research/PRESENTATION_DIRECTOR.md): ONE presentation group runs at a time, its events in order, and an event may hold the rest (a
// wait, a line, a cutscene, a teleport). Groups started meanwhile stand in line, at most 8; the one that runs (while nobody waits)
// or the last in line is not taken again. What an event does and how long it holds is the owner's (`run`).
#include "skate3/missions/runtime.hpp"
#include <algorithm>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skate3::viewer::host {

class PresentationDirector {
public:
    using Event = missions::PresentationEvent;
    using Wait = std::function<bool(float)>; // asked each frame with the seconds that passed; true: over. Empty: nothing to wait for
    struct Group { std::string name; std::vector<Event> events; };
    std::function<Wait(const Group&, const Event&)> run;

    void start(Group group) {
        if (running_) {
            if (line_.size() < 8 && (line_.empty() ? *running_ : line_.back()).name != group.name) line_.push_back(std::move(group));
            return;
        }
        running_ = std::move(group); // an idle director runs it in the same call
        go_on();
    }
    void update(float seconds) {
        if (wait_ && !wait_(seconds)) return;
        wait_ = nullptr;
        go_on();
    }
    bool has(std::string_view name) const { // it runs or stands in line
        return (running_ && running_->name == name) || std::any_of(line_.begin(), line_.end(), [&](const Group& g) { return g.name == name; });
    }
    void clear() {
        running_.reset();
        line_.clear();
        wait_ = nullptr;
        next_ = 0;
    }

private:
    void go_on() {
        while (running_ && !wait_) {
            if (next_ < running_->events.size()) {
                const Event& event = running_->events[next_++];
                wait_ = run(*running_, event);
                continue;
            }
            running_.reset();
            next_ = 0;
            if (!line_.empty()) {
                running_ = std::move(line_.front());
                line_.pop_front();
            }
        }
    }
    std::optional<Group> running_;
    std::size_t next_ = 0;
    std::deque<Group> line_;
    Wait wait_;
};

} // namespace skate3::viewer::host
