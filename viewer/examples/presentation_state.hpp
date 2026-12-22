#pragma once
// ==== presentation director ==== what a challenge's presentation events switch on for as long as the challenge runs
// (research/CAREER_STORY.md "Presentation director"). TU3 registers one provider per kind (8254F360): vtable +8 starts an event,
// +16 says it is finished, +20 undoes everything the provider holds. clear() is that +20 for all of them when the challenge ends;
// the meters are plain writes to the player's Game Settings, so they stay (the PlayerTools provider's +20 does nothing).
#include "skate3/missions/runtime.hpp"
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>
namespace skate3::viewer::host {
struct PresentationState {
    bool fix_in_air{};               // 35 / 36: Actor+1904 bit 23 every tick (82592468) -> Processed2468 bit 3; the game clears it outside the air
    bool evaluate_while_paused{};    // 43 / 44
    bool paused{};                   // 45 / 46: the simulation stands still
    bool minimal_scoring{};          // 49 / 50: hud2/trickdisplay2 SetState 20 + 24 (hidden) / 21 + 25 (82666E50)
    float sim_hz{};                  // 47 / 48: GameplayManager::Update 8256E4F0 posts cMsgSetSimRate{1 / hz, 1 tick} each tick; 0 = normal
    std::uint32_t input_restrictions{}; // 51 ORs a mask into Actor+1908 (82592510), 52 clears it
    // For the host to take: 37 / 38 trick analyzer on / off, 39 / 40 pump meter, 41 / 42 manual meter (82579FD0: one on, the others off);
    // 65 `fe` sound records; 8 the locator to move the player to.
    std::vector<std::uint32_t> meters;
    std::vector<std::string> sounds;
    // shortcut: 8 does not hold its group until the player has arrived (TU3 waits for the teleport message, 8257A628), the port's teleport
    // is done within the tick; upgrade if a group needs the loading time between.
    std::optional<std::string> teleport;
    void clear() {
        PresentationState next;
        next.meters = std::move(meters);
        next.sounds = std::move(sounds);
        *this = std::move(next);
    }
    // Runs one event; false when it is not one of these.
    bool run(const missions::PresentationEvent& ev) {
        switch (ev.type) {
        case 8:
            if (!ev.arg1.empty()) teleport = ev.arg1;
            return true;
        case 35: case 36: fix_in_air = ev.type == 35; return true;
        case 37: case 38: case 39: case 40: case 41: case 42: meters.push_back(ev.type); return true;
        case 43: case 44: evaluate_while_paused = ev.type == 43; return true;
        case 45: case 46: paused = ev.type == 45; return true;
        case 47: sim_hz = std::strtof(ev.arg1.c_str(), nullptr); return true;
        case 48: sim_hz = 0.f; return true;
        case 49: case 50: minimal_scoring = ev.type == 49; return true;
        case 51: input_restrictions |= static_cast<std::uint32_t>(std::strtoul(ev.arg1.c_str(), nullptr, 10)); return true;
        case 52: input_restrictions = 0; return true;
        case 65: if (!ev.arg1.empty()) sounds.push_back(ev.arg1); return true;
        default: return false;
        }
    }
};
// cChallengePresentationDirector: one group plays at a time, its events in order; the others wait in a queue.
struct PresentationGroup {
    std::string objective, source;
    std::vector<missions::PresentationEvent> events;
    std::size_t next{};
    float wait{};    // 4 Wait, or the limit of a waited speech
    bool speech{};   // 2 Speech: `wait` ends early with the line
};
} // namespace skate3::viewer::host
