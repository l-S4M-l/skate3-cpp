#pragma once
// HOST input (Windows): the game's pads. Replaces the deck viewer's per-slot XInputGetState loop and fills the same four
// slots with the same Xbox 360 pad word, from
//   - automatic mode (no controller config file in input_configs): every XInput pad exactly as before (XInputGetState
//     from Xinput9_1_0, its own slot, empty slots re-polled once a second), and every DualShock 3 / DualShock 4 / DualSense
//     found over HID in the next free slot with RPCS3's default config for its handler;
//   - config mode (an RPCS3 input config, pad_config.hpp resolve_profile): RPCS3 players 1..4 = slots 0..3, each through
//     its handler (DS3 / DS4 / DualSense over HID, XInput, MMJoystick, Keyboard; SDL players through the native handler of
//     the same pad) and RPCS3's mapping (pad_mapping.hpp).
// HID pads are read on a worker thread (like RPCS3's pad thread); poll() only maps the latest reports. poll() also looks at
// the config files every 2 s and loads them again when they change (the controller config app saves while the game runs).
#include "skate3/input/pad_config.hpp"
#include "skate3/input/pad_mapping.hpp"
#include "skate3/input/ps_pads.hpp"

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace skate3::input::pad {

inline constexpr std::size_t game_slots = 4;

struct SlotState {
    XboxPad pad;
    bool subtype_7 = false; // XInputGetCapabilities SubType == 7 (XInput pads only)
};

struct ManagerOptions {
    std::filesystem::path input_configs; // _internal\input_configs (RPCS3's folder layout)
    std::string profile;                 // config.ini controller_profile: a global profile name (RPCS3's --input-config)
    bool real_devices = true;            // false with --no-controller: no XInput / HID / joystick / keyboard reads
    std::optional<ps::Model> virtual_pad; // --virtual-pad: a scripted pad of this model (hidden tests)
    bool virtual_bluetooth = false;
    // --virtual-pad-input "FROM-TO:button+button,...": the virtual pad holds these PS buttons on poll() calls FROM..TO (inclusive)
    // instead of the default script (cross circle square triangle l1 r1 l2 r2 l3 r3 start select ps up down left right).
    std::string virtual_input;
    bool trace = false;                 // PAD_STATE lines whenever a slot's pad word changes
    std::ostream* log = nullptr;
};

// ==== controller reconnect ==== (HOST; 2026-12-07, user: "some users are reporting that sometimes if a controller has a partially
// bad connection the controller gets lost and the player has to unplug and then replug the controller")
// - A PlayStation pad seen streaming (200 reports since it opened) whose reads then stop for this long (a read left waiting on a
//   half-dropped link never ends nor fails) is closed and opened again at the next scan (every 2 s); a pad found again at the same
//   device path keeps its number and its place (connection order), so player 1 stays player 1.
inline constexpr double hid_silence_reopen_seconds = 2.5;
// - The XInput pad a player configured as "XInput Pad #configured" (1-based) reads: that one while it is connected, else the lowest
//   connected number that no player is set to and no player took this poll (a pad that dropped out can come back under another
//   number: Windows gives it the lowest free one). 0 = none.
int xinput_number_for(int configured, const std::array<bool, 4>& connected, const std::array<bool, 4>& claimed);

// A device a handler can see right now (the config app lists these).
struct DeviceListing {
    Handler handler = Handler::null;
    std::string name;      // RPCS3's device name ("DS4 Pad #1")
    std::string detail;    // "USB" / "Bluetooth" / "battery 80%" ...
};

class Manager {
public:
    explicit Manager(ManagerOptions options);
    ~Manager();
    Manager(const Manager&) = delete;
    Manager& operator=(const Manager&) = delete;

    // Once per game read: slots[i] = the pad in game slot i (nullopt = none); seconds = the time since the previous call. The deck
    // viewer reads once per game tick (config.ini [dev] pad_poll_hz 60, as TU3) or every frame (0); the virtual pad's script and
    // the PAD_STATE frame numbers count these calls.
    void poll(std::array<std::optional<SlotState>, game_slots>& slots, double seconds);

    bool automatic() const { return automatic_; }
    const InputConfig& config() const { return config_; }
    const ResolvedProfile& profile() const { return profile_; }
    const std::filesystem::path& input_configs() const { return options_.input_configs; }
    std::vector<DeviceListing> devices() const;
    // The raw input values of one device in its handler's key table (key_table(handler)): the config app's "press an input"
    // capture and live preview. Empty when the device is not connected.
    std::vector<std::uint16_t> raw_values(Handler handler, const std::string& device);
    // What drives game slot i now ("DualSense Pad #1 (USB)", "XInput Pad #1", "") and its battery (-1 unknown).
    std::string slot_source(std::size_t slot) const;
    int slot_battery(std::size_t slot) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool automatic_ = true;
    InputConfig config_{};
    ResolvedProfile profile_{};
    ManagerOptions options_;
    void rebuild_mappers();
    void load_config(bool reload); // resolve_profile + parse; poll() calls it again (reload) when the files change
};

} // namespace skate3::input::pad
