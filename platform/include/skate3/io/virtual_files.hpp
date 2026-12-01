#pragma once
// ==== iso playtest ==== Files inside the player's Skate 3 disc image and DLC packages, seen as ordinary folders.
//
// The game reads the retail files straight out of the Xbox 360 ISO and the DLC packages (research/ISO_PLAYTEST.md): a
// mounted container's files appear under "<container path>\<path inside it>", e.g. "...\gamedata\skate 3.iso\data\big\db.big"
// or "...\gamedata\DLC\E8CB22B7...\dway_park_00000000.big", and the container itself looks like a folder. Every open, test
// and listing in skate3::io (long_path.hpp) asks the installed VirtualFiles first; paths outside every container go to the
// real file system unchanged. Nothing is extracted or converted.
//
// The implementation (disc image and STFS readers, the mount table) is skate3::assets::mount_container
// (assets/include/skate3/assets/game_volume.hpp); this header is only the hook, so skate3::io stays header-only and a
// program that mounts nothing pays one pointer test per call.
#include <cstdint>
#include <filesystem>
#include <memory>
#include <streambuf>
#include <vector>

namespace skate3::io {

struct VirtualEntry {
    std::filesystem::path name;  // the entry's own name (no folder)
    bool directory = false;
    std::uint64_t size = 0;
};

class VirtualFiles {
public:
    struct Stat {
        bool exists = false, directory = false;
        std::uint64_t size = 0;
        std::filesystem::file_time_type time{};  // the container's own time
    };
    virtual ~VirtualFiles() = default;
    // `path` is long_path() form. Each returns false when `path` is not a mounted container or inside one: the real file
    // system answers then. Otherwise it answers itself (stat: exists = false when nothing is there; list: found = false
    // when there is no such folder; open: out = nullptr when there is no such file).
    virtual bool stat(const std::filesystem::path& path, Stat& out) const = 0;
    virtual bool list(const std::filesystem::path& dir, std::vector<VirtualEntry>& out, bool& found) const = 0;
    virtual bool open(const std::filesystem::path& path, std::unique_ptr<std::streambuf>& out) const = 0;
};

// The installed layer (nullptr = none). Set once at startup, before any other thread reads files; never cleared.
inline const VirtualFiles*& virtual_files() {
    static const VirtualFiles* layer = nullptr;
    return layer;
}

} // namespace skate3::io
