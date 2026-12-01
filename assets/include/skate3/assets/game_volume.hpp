// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== iso playtest ==== The player's Skate 3 disc image and Xbox 360 packages (title update, DLC), read in place.
//
// mount_container() opens an Xbox 360 game-disc image (XDVDFS / "XISO", game-only or full-disc rip) or an STFS package
// (CON / LIVE / PIRS) and makes its files visible to skate3::io as "<container path>\<path inside it>" (virtual_files.hpp):
// the game then opens "...\skate 3.iso\data\big\db.big" or "...\DLC\E8CB22B7...\dway_park_00000000.big" like any file.
// Nothing is extracted: a disc file is one run of sectors in the image, a package file is followed block by block through
// its hash tables (non-contiguous files too). Read only.
//
// Formats as in tools/setup/xdvdfs.py and tools/setup/stfs.py (the SETUP readers, checked byte for byte against the
// extracted files) and assets/src/stfs_package.cpp.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace skate3::assets {

enum class ContainerKind { none, disc_image, package };

struct MountedContainer {
    std::filesystem::path path;       // as given (plain form)
    ContainerKind kind = ContainerKind::none;
    std::uint32_t title_id = 0;       // packages: 0x454108E6 = Skate 3
    std::uint32_t content_type = 0;   // packages: 2 = DLC (marketplace content), 0xB0000 = title update, 1 = saved game
    std::string display_name;         // packages: the dashboard name ("Danny Way's Hawaiian Dream")
    std::uint64_t partition = 0;      // disc images: where the game partition starts in the image
    std::size_t files = 0;
    std::uint64_t bytes = 0;          // total size of its files
};

// What `path` holds, from its first sectors (none for anything else, or when it cannot be read).
ContainerKind identify_container(const std::filesystem::path& path);

// Mounts `path` (once; a second call returns the same record) and installs the virtual file layer into skate3::io.
// Throws std::runtime_error when it is not a disc image or package, or is damaged.
MountedContainer mount_container(const std::filesystem::path& path);

std::vector<MountedContainer> mounted_containers();

// The files of a mounted container, '/'-separated paths inside it (folders not listed), for checks and logs.
std::vector<std::string> container_files(const std::filesystem::path& path);

} // namespace skate3::assets
