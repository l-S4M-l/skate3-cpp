// SPDX-License-Identifier: GPL-3.0-only
// ==== dev setup ==== Where the player's own Skate 3 files are (research/DEV_SETUP.md).
//
// SETUP.cmd takes the game's files out of the player's ISO, title update and DLC packages UNCHANGED into
//   <skate 3 files>/prepared/game/default.xex, prepared/game/data/{big,content,anim,audio,fe,movies}
//   <skate 3 files>/prepared/tu3/default.xexp
//   <skate 3 files>/prepared/dlc/<package>/<name>.big
// and writes <skate 3 files>/prepared/setup.json. The game reads those files directly (AGENTS.md "Never convert game files").
//
// The "skate 3 files" folder is found, first match wins:
//   1. set_root() (the deck viewer's --skate3-files DIR)
//   2. the environment variable SKATE3_FILES (one copy shared by several checkouts / worktrees)
//   3. a "skate 3 files" folder holding prepared/setup.json, up from the working folder, then up from the executable's folder.
// Explicit options such as --game-data still win over all of this where a caller has them.
//
// ==== iso playtest ==== set_disc() (the playtest exe, tools/deck_viewer/playtest_layout.hpp) points everything at a mounted
// disc image instead: data_dir() = <iso>/data, default_xex() = <iso>/default.xex, dlc_dir() = the folder of DLC packages,
// default_xexp() = the title update's default.xexp it found in gamedata (==== xex reader ====, research/XEX_READER.md).
#pragma once
#include "skate3/io/long_path.hpp"

#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>

namespace skate3::game_files {
namespace detail {
inline std::mutex& mutex() { static std::mutex m; return m; }
inline std::optional<std::filesystem::path>& root_override() { static std::optional<std::filesystem::path> r; return r; }
inline std::optional<std::optional<std::filesystem::path>>& cached() { static std::optional<std::optional<std::filesystem::path>> c; return c; }
struct Disc { std::filesystem::path image, dlc, xexp; };
inline std::optional<Disc>& disc() { static std::optional<Disc> d; return d; }
inline bool is_prepared(const std::filesystem::path& files) {
    std::error_code ec;
    return !files.empty() && skate3::io::is_regular_file(files / "prepared" / "setup.json", ec);
}
inline std::filesystem::path environment(const char* name) {
#ifdef _MSC_VER
    char* value = nullptr;
    std::size_t length = 0;
    std::filesystem::path out;
    if (_dupenv_s(&value, &length, name) == 0 && value && *value) out = std::filesystem::path(std::string(value));
    std::free(value);
    return out;
#else
    const char* value = std::getenv(name);
    return value && *value ? std::filesystem::path(value) : std::filesystem::path{};
#endif
}
inline std::filesystem::path executable_dir() {
#ifdef _MSC_VER
    // The CRT's copy of the program path (no <windows.h> in this widely included header).
    wchar_t* wide = nullptr;
    if (_get_wpgmptr(&wide) == 0 && wide && *wide) return std::filesystem::path(wide).parent_path();
    char* narrow = nullptr;
    if (_get_pgmptr(&narrow) == 0 && narrow && *narrow) return std::filesystem::path(std::string(narrow)).parent_path();
#endif
    return {};
}
inline std::filesystem::path search_up(std::filesystem::path dir) {
    std::error_code ec;
    dir = std::filesystem::absolute(dir, ec);
    for (; !dir.empty(); dir = dir.parent_path()) {
        if (is_prepared(dir / "skate 3 files")) return dir / "skate 3 files";
        if (dir == dir.parent_path()) break;
    }
    return {};
}
inline std::optional<std::filesystem::path> find_root() {
    if (const auto& r = root_override()) return is_prepared(*r) ? std::optional(*r) : std::nullopt;
    if (const auto env = environment("SKATE3_FILES"); !env.empty()) return is_prepared(env) ? std::optional(env) : std::nullopt;
    if (auto up = search_up("."); !up.empty()) return up;
    if (const auto exe = executable_dir(); !exe.empty())
        if (auto up = search_up(exe); !up.empty()) return up;
    return std::nullopt;
}
} // namespace detail

// --skate3-files DIR: use this folder (it must hold prepared/setup.json).
inline void set_root(std::filesystem::path files) {
    std::lock_guard lock(detail::mutex());
    detail::root_override() = std::move(files);
    detail::cached().reset();
}

// ==== iso playtest ==== a mounted disc image (assets::mount_container), the folder its DLC packages are mounted in and the
// title update's default.xexp (a bare file or one inside a mounted TU package; "" = none: SETUP's copy is NOT used then).
inline void set_disc(std::filesystem::path image, std::filesystem::path dlc, std::filesystem::path xexp = {}) {
    std::lock_guard lock(detail::mutex());
    detail::disc() = detail::Disc{std::move(image), std::move(dlc), std::move(xexp)};
}
inline std::optional<std::filesystem::path> disc_image() {
    std::lock_guard lock(detail::mutex());
    if (!detail::disc()) return std::nullopt;
    return detail::disc()->image;
}

// The "skate 3 files" folder SETUP prepared, if there is one.
inline std::optional<std::filesystem::path> root() {
    std::lock_guard lock(detail::mutex());
    if (!detail::cached()) detail::cached() = detail::find_root();
    return *detail::cached();
}

// <root>/prepared/... ("" when the files are not set up or the file is missing).
inline std::filesystem::path prepared_file(const std::filesystem::path& relative) {
    const auto r = root();
    if (!r) return {};
    std::error_code ec;
    const auto path = *r / "prepared" / relative;
    return skate3::io::exists(path, ec) ? path : std::filesystem::path{};
}
// The disc's data folder (big/, content/, anim/, audio/, fe/, movies/).
inline std::filesystem::path data_dir() {
    if (const auto image = disc_image()) return *image / "data";
    const auto db = prepared_file("game/data/big/db.big");
    return db.empty() ? db : db.parent_path().parent_path();
}
// The data folder's big/ (what the deck viewer's --game-data names).
inline std::filesystem::path big_dir() {
    const auto data = data_dir();
    return data.empty() ? data : data / "big";
}
inline std::filesystem::path default_xex() {
    if (const auto image = disc_image()) return *image / "default.xex";
    return prepared_file("game/default.xex");
}
inline std::filesystem::path default_xexp() {
    {
        std::lock_guard lock(detail::mutex());
        if (detail::disc()) return detail::disc()->xexp;
    }
    return prepared_file("tu3/default.xexp");
}
// The DLC packs' .big files, one folder per package (assets::dlc_bigs_in reads this layout).
inline std::filesystem::path dlc_dir() {
    {
        std::lock_guard lock(detail::mutex());
        if (detail::disc()) return detail::disc()->dlc;
    }
    return prepared_file("dlc");
}

} // namespace skate3::game_files
