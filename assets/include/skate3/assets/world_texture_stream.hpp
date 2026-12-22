// SPDX-License-Identifier: GPL-3.0-only
// TU3's texture streaming around the player, on the district's own world stream.
//
// TU3 (research/WORLD_STREAMING_TEXTURES.md, RECOVERED unless marked):
//  - A district has three streams of 100 m cells: Pres (render: models and their textures; cells centred on 50 + 100k), Sim
//    (collision) and Tex (high-resolution copies of the textures, cells centred on 100k). Every Tex texture has a Pres twin with the
//    same name at 1/4 or 1/8 the width and its own mip chain (data). A Tex cell holds its own copy of every texture its area uses
//    (University: 6,427 copies of 689 textures in 172 cells, 524 MB), cube maps included.
//  - cAssetStreamSystem keeps one focus per stream type, all at the local skater (Pres_ / Sim_LocalPlayerStreamerController
//    8272AA88 / 8272AB80 -> cGameAssetManager::MoveStreamFocus 824787E8). The focus's cell (sub_8247D9B0: S = cell width,
//    O = S/2 - |first min x| % S) selects that cell's neighbour list, built once (sub_8247CB80): every cell whose AABB overlaps the
//    cell centre +- (R - 5) m, R = {200, 100, 100} for Pres / Sim / Tex (image 0x8225185C). FindCollections 8247B3A0 sorts it by
//    distance and keeps the 4 nearest for Tex. The old and new lists are diffed (sub_8247DCF0): new cells become load requests,
//    dropped cells unload requests, each cancelling a pending opposite request. UpdateAssetStreamManager 82479C30 starts one
//    request per call, unloads before loads, Tex last, nearest first (LoadBestCollection 824798C8) once in gameplay.
//  - Teleports / world loads pump the same loop until the focus is loaded (sub_828A3708); for Tex at least one cell (sub_8247C230).
//  - The cell list is the stream's .xss / .xsm (CSPA / CMAP): TU3 knows a cell's contents only once it has read it.
//
// Port (HOST, labelled): the resident set is the district's Pres copies (world_district.hpp load_district reads them with the
// geometry). A Tex cell near the focus is read whole on a background thread when it is requested (no index of the archive and no
// cache file: nothing is read up front but the .xss / .xsm); each texture in it whose name is a district texture of the same shape
// (2D / cube) replaces the Pres copy until no loaded cell holds it. INFERRED: a loaded Tex texture takes over from its Pres twin of
// the same name (the asset manager resolves the name to the newest copy).
#pragma once
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/xenos_texture.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace skate3::assets {

struct WorldTextureStreamOptions {
    bool stream = true;       // false: the resident copies only (no Tex streaming)
    bool flip_rows = true;    // map_writer's row flip, so the converted UVs sample the originals as they did the converted texels
};

class WorldTextureStream {
public:
    using Textures = std::unordered_map<std::string, std::shared_ptr<const GpuTexture>>;
    // `resident`: the district's textures by package name (load_district's District::textures, the Pres copies). Reads only the Tex
    // stream's .xss / .xsm; throws std::runtime_error when they are unreadable.
    WorldTextureStream(std::unique_ptr<WorldArchive>, Textures resident, const WorldTextureStreamOptions& = {});
    ~WorldTextureStream();
    WorldTextureStream(const WorldTextureStream&) = delete;
    WorldTextureStream& operator=(const WorldTextureStream&) = delete;

    const std::string& district() const;
    // A texture of this district (its resident copy exists); `cube`: a cube map.
    bool known(std::string_view key, bool* cube = nullptr) const;
    // The copy to upload at load (the Pres copy); nullptr when the name is not a texture of this district.
    std::shared_ptr<const GpuTexture> resident(std::string_view key) const;

    // MoveStreamFocus: world x / z (metres). A replay can request the nearby cells of a second point.
    // The union is recomputed on the next poll.
    void set_focus(float x, float z, std::optional<std::array<float, 2>> second_focus = {});
    std::optional<std::array<float, 2>> focus() const;

    // One change of a texture's GPU copy: `high` = the Tex copy to show, nullptr = back to the resident copy.
    struct Change {
        std::string key;
        std::shared_ptr<const GpuTexture> high;
    };
    // Main thread, once a frame: collects the finished background load, re-evaluates the focus, and starts at most one request
    // (an unload, else the nearest pending load). Returns the texture changes to apply.
    std::vector<Change> poll();
    // Teleport / first frame (TU3 sub_828A3708): pumps poll() until every wanted Tex cell is loaded (or `timeout`).
    std::vector<Change> load_focus_blocking(std::chrono::milliseconds timeout);

    struct Stats {
        std::size_t resident_textures{}, cube_textures{}, tex_cells{};
        std::uint64_t resident_bytes{};       // the resident copies
        std::uint64_t streamed_bytes{};       // Tex copies currently swapped in
        std::size_t streamed_textures{}, loaded_cells{}, wanted_cells{}, pending_loads{};
        std::size_t cell_loads{}, cell_unloads{};
        double cells_ms{};                    // construction: .xss / .xsm and the neighbour lists
        double last_cell_ms{};                // last background cell load (read + decode)
        std::uint64_t last_cell_bytes{};      // its cell file size
        std::string focus_cell;
    };
    Stats stats() const;
    // The Tex cells loaded now (names), for logs / tests.
    std::vector<std::string> loaded_cells() const;
    // The high-resolution copies swapped in now (to give a renderer that re-uploaded the map the same state).
    std::vector<Change> current() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace skate3::assets
