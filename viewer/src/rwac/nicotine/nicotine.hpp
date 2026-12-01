// Nicotine, the dynamic mixer (`Nicotine::IDynamicMixer`, `NFSMixMaster`, `NFSMixMap`,
// `NFSMixShape`; 0x829c9f10-0x829d2a28). `AudioSystem::InitializeMixer` 0x824ed830 creates it with
// 13 mixer states and loads `data\audio\MixMapSK8.mxb`; `AudioSystem::Update` 0x82507b88 runs
// `ProcessMixMap` in every second update group with the accumulated frame time.
//
// `SnapshotMixer` is never initialised in this game (nothing loads a snapshot header), so its
// `Update` and `AttachToMixMap` return at once and it is not ported.
//
// C++ port of skate2-audio `nicotine/mod.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). `map.hpp`'s `DMixIoId`, `MixMap`, `MixerHost` and
// `PresetType` (the Rust `pub use`) live in this namespace already.
#pragma once

#include "map.hpp"
#include "shape.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac::nicotine {

// `Nicotine::IDynamicMixer`.
class DynamicMixer {
public:
    // `miCamState`: -1 from the constructor 0x829c9f10, and nothing in the game changes it.
    std::int32_t cam_state{-1};

private:
    std::optional<MixMap> map_;

public:
    DynamicMixer() = default;

    // `CreateMixer` 0x829ca168 with `num_states` (`MAP_CREATE_PARAMS::NumMixStates`), then
    // `InitMap` 0x829c9f48.
    void init_map(std::vector<std::uint8_t> data, std::size_t num_states, MixerHost& host) {
        map_.emplace(std::move(data), num_states, host);
    }

    // `ProcessMixMap` 0x829c9fb0: `NFSMixMaster::ProcessMixMap` only runs once the map is ready.
    void process_mix_map(float dt) {
        if (map_) {
            map_->process(dt, cam_state);
        }
    }

    const MixMap* map() const { return map_ ? &*map_ : nullptr; }

    MixMap* map_mut() { return map_ ? &*map_ : nullptr; }
};

} // namespace skate3::viewer::audio::rwac::nicotine
