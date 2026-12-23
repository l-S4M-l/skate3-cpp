#pragma once
// ==== iso playtest ==== The playtest is one exe next to the player's game files (research/ISO_PLAYTEST.md). User, 2026-11-17:
// "the playtest should literally be just the iso file and pack all the dlls and shi into the exe have the root folder just have
// skate 3.exe", "i dont want a _internal file", "have a gamedata folder ... with the iso in and then in that folder also have a
// /DLC folder".
//
//   skate 3.exe            this program; the files the game cannot read from the ISO yet are packed onto its end (below)
//   config.ini             the testers' settings (playtest_config.hpp; written with the defaults when missing)
//   gamedata\<any>.iso     the player's Skate 3 disc image, read in place (assets::mount_container, nothing extracted)
//   gamedata\<TU package>  ==== xex reader ==== the Title Update 3 package as it comes off the console
//                          (TU_12K2276_000000C000000.00000000000O3) or a bare default.xexp (a package also in DLC\). The
//                          game maps the ISO's default.xex + this default.xexp itself (research/XEX_READER.md).
//   gamedata\DLC\<pkg>     the DLC packages as they come off the console (optional; each one found is mounted)
//   gamedata\profile\      made by the game: the save (SKATER.P) and the career progress
//   gamedata\input_configs RPCS3-style controller settings (F8 in the game opens the controller settings window)
//   gamedata\cache\        made by the game: the packed files (cache\files, the working folder), the retail cache, Vulkan caches
//   gamedata\last_run.log  this run's output, for bug reports
//
// Started without a map argument from a folder that has gamedata\ (a double-click), the exe does what launch.bat did: mounts
// the ISO and DLC, unpacks its packed files into gamedata\cache\files when they changed, works from there, writes the log,
// and starts the game with the playtest's arguments (University, the physical skater, the player's own files) plus any it was
// given. Anything else (a dev build in build\..., a test run with a map argument) runs exactly as before.
//
// ==== game files prompt ==== (user, 2026-11-18: "if the game is opened with no iso have it ask you for the skate 3 iso and
// then after it gets the iso make it ask for the dlc files", "we also need it to ask for the TU3 update"). The playtest build
// alone in a folder makes gamedata\ itself. With no disc image in gamedata\ (and none remembered in gamedata\iso.txt) it asks
// for the ISO in a file window and remembers its path there (the 6.4 GB image is read where it is); with no title update it
// asks for TU3; right after an ISO is chosen it asks for the DLC (any number, Cancel = none). The TU3 and DLC files are
// hard-linked (same drive) or copied into gamedata\ / gamedata\DLC\, where the game's DLC finder lists them. Hidden runs never
// show a window; SKATE3_TEST_PICK_ISO / _TU / _DLC (files joined by '|', empty = Cancel) answer it in tests.
//
// `skate 3.exe -controller` (the playtest's "controller config.bat") only unpacks the packed files and opens the controller
// settings window, the same as F8 in the game (main.cpp).
//
// The pack (written by tools/make_playtest.py, appended after the PE image, which Windows does not load):
//   [exe][file bytes ...][index text][trailer: "S3PLYPK1" + u64 index offset + u64 index size + u64 0]
//   index text: "S3PACK 1 <build id> <pack id>\n" then one "<offset> <size> <hash> <path>\n" per file ('/' separators,
//   offsets from the start of the exe, hash = BLAKE2b-64 of the bytes in hex: only compared, to skip unchanged files).
//   ==== smaller exe ==== (user, 2026-11-19: "look into why my exe is so large ... try and get it smaller") "S3PACK 2": each line
//   is "<offset> <stored> <size> <hash> <path>": `stored` bytes in the exe, a zlib stream (RFC 1950) of the file when stored !=
//   size (make_playtest.py keeps a file raw unless deflate is strictly smaller); the hash is of the file itself. The unpack
//   inflates on every core (assets::zlib_decompress). 468 MB of packed files deflate to ~131 MB.
#include "skate3/assets/game_volume.hpp"
#include "skate3/assets/zlib_inflate.hpp"
#include "skate3/game_files.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/xex/xex_image.hpp"
#include "skate3/io/plain_name.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <fcntl.h>
#include <io.h>
#ifdef _MSC_VER
#pragma comment(lib, "comdlg32.lib")
#endif
#endif

namespace playtest_layout {

namespace fs = std::filesystem;

struct PackEntry {
    std::uint64_t offset = 0, size = 0;
    std::uint64_t stored = 0; // bytes in the exe: == size raw, else a zlib stream (S3PACK 2)
    std::string hash, path;
};
struct Pack {
    std::string build_id, pack_id;
    std::vector<PackEntry> files;
};

struct Layout {
    fs::path exe, root, gamedata, iso, dlc, title_update, config, profile, input_configs, cache, files, log;
    std::optional<Pack> pack;
    std::vector<std::string> notes; // what was found, for the log
};

inline fs::path executable_path() {
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    buffer.resize(length);
    return fs::path(buffer);
#else
    return {};
#endif
}

// The pack on the end of `exe`, if it has one.
inline std::optional<Pack> read_pack(const fs::path& exe) {
    skate3::io::ifstream in(exe, std::ios::binary);
    if (!in) return std::nullopt;
    in.seekg(0, std::ios::end);
    const std::int64_t size = static_cast<std::int64_t>(in.tellg());
    if (size < 32) return std::nullopt;
    std::array<char, 32> trailer{};
    in.seekg(size - 32);
    in.read(trailer.data(), 32);
    if (!in || std::memcmp(trailer.data(), "S3PLYPK1", 8) != 0) return std::nullopt;
    std::uint64_t index_offset = 0, index_size = 0;
    std::memcpy(&index_offset, trailer.data() + 8, 8);
    std::memcpy(&index_size, trailer.data() + 16, 8);
    if (index_offset + index_size > static_cast<std::uint64_t>(size) - 32 || index_size > (64u << 20))
        throw std::runtime_error("the files packed into " + exe.filename().string() + " are damaged (bad index)");
    std::string text(static_cast<std::size_t>(index_size), '\0');
    in.seekg(static_cast<std::streamoff>(index_offset));
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    std::istringstream lines(text);
    Pack pack;
    std::string header, version;
    if (!(lines >> header >> version >> pack.build_id >> pack.pack_id) || header != "S3PACK" || (version != "1" && version != "2"))
        throw std::runtime_error("the files packed into " + exe.filename().string() + " are damaged (bad header)");
    const bool deflated = version == "2"; // ==== smaller exe ==== "<offset> <stored> <size> <hash> <path>"
    std::string line;
    std::getline(lines, line);
    while (std::getline(lines, line)) {
        if (line.empty()) continue;
        std::istringstream fields(line);
        PackEntry e;
        if (!(fields >> e.offset)) throw std::runtime_error("the packed file list is damaged");
        if (deflated && !(fields >> e.stored)) throw std::runtime_error("the packed file list is damaged");
        if (!(fields >> e.size >> e.hash)) throw std::runtime_error("the packed file list is damaged");
        if (!deflated) e.stored = e.size;
        std::getline(fields >> std::ws, e.path);
        if (e.path.empty() || e.path.find("..") != std::string::npos || e.path.front() == '/' || e.path.find(':') != std::string::npos ||
            e.offset + e.stored > index_offset)
            throw std::runtime_error("the packed file list is damaged (" + e.path + ")");
        pack.files.push_back(std::move(e));
    }
    return pack;
}

// The previous unpack's list ("<hash> <size> <path>" per file), path -> hash.
inline fs::path from_u8(const std::string& s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size())); }

inline std::map<std::string, std::string> read_manifest(const fs::path& manifest, std::string& pack_id) {
    std::map<std::string, std::string> out;
    skate3::io::ifstream in(manifest, std::ios::binary);
    std::string line;
    if (!std::getline(in, line)) return out;
    pack_id = line;
    while (std::getline(in, line)) {
        std::istringstream fields(line);
        std::string hash, size, path;
        if (fields >> hash >> size && std::getline(fields >> std::ws, path)) out[path] = hash;
    }
    return out;
}

// Unpacks the pack into layout.files where it changed: files of an earlier pack that are gone are removed, files the game
// wrote itself (not in any pack) are left alone. Returns how many files were written.
inline std::size_t sync_pack(const Layout& layout) {
    const Pack& pack = *layout.pack;
    const fs::path manifest = layout.cache / "files.manifest";
    std::string previous_id;
    const auto previous = read_manifest(manifest, previous_id);
    std::error_code ec;
    if (previous_id == pack.pack_id && skate3::io::is_directory(layout.files, ec)) return 0;
    skate3::io::create_directories(layout.files);
    std::map<std::string, bool> now;
    std::vector<const PackEntry*> todo;
    for (const PackEntry& e : pack.files) {
        now[e.path] = true;
        const fs::path dest = layout.files / from_u8(e.path);
        const auto old = previous.find(e.path);
        if (old != previous.end() && old->second == e.hash && skate3::io::exists(dest, ec) && skate3::io::file_size(dest, ec) == e.size) continue;
        todo.push_back(&e);
    }
    // ==== smaller exe ==== the files to write, on every core (each worker its own read handle; a deflated file is inflated in
    // memory: the largest packed file is tens of MB). The first failure stops the others and is thrown here.
    std::atomic<std::size_t> next{0};
    std::atomic<bool> failed{false};
    std::exception_ptr failure;
    std::mutex failure_mutex;
    const auto work = [&] {
        try {
            skate3::io::ifstream in(layout.exe, std::ios::binary);
            if (!in) throw std::runtime_error("cannot read " + layout.exe.string());
            std::vector<char> buffer(4 << 20);
            std::vector<std::uint8_t> stored;
            for (std::size_t i; !failed && (i = next++) < todo.size();) {
                const PackEntry& e = *todo[i];
                const fs::path dest = layout.files / from_u8(e.path);
                std::error_code dir_ec;
                skate3::io::create_directories(dest.parent_path(), dir_ec);
                fs::path part = dest;
                part += ".part";
                struct PartCleanup { // a .part left by a failure is removed
                    const fs::path& part; bool done = false;
                    ~PartCleanup() { if (!done) { std::error_code e; skate3::io::remove(part, e); } }
                } cleanup{part};
                {
                    skate3::io::ofstream out(part, std::ios::binary | std::ios::trunc);
                    if (!out) throw std::runtime_error("cannot write " + dest.string() + " (is the game folder read-only?)");
                    in.seekg(static_cast<std::streamoff>(e.offset));
                    if (e.stored != e.size) {
                        stored.resize(static_cast<std::size_t>(e.stored));
                        in.read(reinterpret_cast<char*>(stored.data()), static_cast<std::streamsize>(stored.size()));
                        if (!in) throw std::runtime_error("the files packed into " + layout.exe.filename().string() + " are damaged");
                        std::vector<std::uint8_t> bytes;
                        try {
                            bytes = skate3::assets::zlib_decompress(stored, static_cast<std::size_t>(e.size));
                        } catch (const std::exception& z) {
                            throw std::runtime_error("the files packed into " + layout.exe.filename().string() + " are damaged (" + e.path + ": " + z.what() + ")");
                        }
                        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                    } else {
                        for (std::uint64_t left = e.size; left;) {
                            const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(left, buffer.size()));
                            in.read(buffer.data(), static_cast<std::streamsize>(n));
                            if (!in) throw std::runtime_error("the files packed into " + layout.exe.filename().string() + " are damaged");
                            out.write(buffer.data(), static_cast<std::streamsize>(n));
                            left -= n;
                        }
                    }
                    if (!out) throw std::runtime_error("cannot write " + dest.string() + " (is the disk full?)");
                }
                std::error_code remove_ec;
                skate3::io::remove(dest, remove_ec);
                skate3::io::rename(part, dest);
                cleanup.done = true;
            }
        } catch (...) {
            std::lock_guard lock(failure_mutex);
            if (!failure) failure = std::current_exception();
            failed = true;
        }
    };
    const std::size_t workers = std::min<std::size_t>(todo.size(), std::clamp(std::thread::hardware_concurrency(), 1u, 8u));
    std::vector<std::thread> threads;
    for (std::size_t t = 1; t < workers; ++t) threads.emplace_back(work);
    work();
    for (auto& t : threads) t.join();
    if (failure) std::rethrow_exception(failure);
    const std::size_t written = todo.size();
    for (const auto& [path, hash] : previous)
        if (!now.count(path)) skate3::io::remove(layout.files / from_u8(path), ec);
    {
        skate3::io::ofstream out(manifest, std::ios::binary | std::ios::trunc);
        out << pack.pack_id << '\n';
        for (const PackEntry& e : pack.files) out << e.hash << ' ' << e.size << ' ' << e.path << '\n';
    }
    return written;
}

// The playtest layout when the exe should start as the playtest: a gamedata folder beside it and no map argument (the first
// argument is not a file / profile name: nothing, or only --flags). nullopt = run as before. make_gamedata (the playtest
// build): a missing gamedata\ (and its DLC\) is made instead, so the exe alone in a folder starts as the playtest and asks
// for the game files.
inline std::optional<Layout> detect(int argc, char** argv, bool make_gamedata = false) {
    if (argc > 1 && argv[1][0] != '-') return std::nullopt;
    Layout l;
    l.exe = executable_path();
    if (l.exe.empty()) return std::nullopt;
    l.root = l.exe.parent_path();
    l.gamedata = l.root / "gamedata";
    std::error_code ec;
    if (!skate3::io::is_directory(l.gamedata, ec)) {
        if (!make_gamedata) return std::nullopt;
        skate3::io::create_directories(l.gamedata / "DLC", ec);
        if (!skate3::io::is_directory(l.gamedata, ec)) return std::nullopt;
    }
    l.dlc = l.gamedata / "DLC";
    l.config = l.root / "config.ini";
    l.profile = l.gamedata / "profile";
    l.input_configs = l.gamedata / "input_configs";
    l.cache = l.gamedata / "cache";
    l.files = l.cache / "files";
    l.log = l.gamedata / "last_run.log";
    return l;
}

// The disc image in gamedata (an .iso first; any file that is a Skate 3 disc image otherwise).
inline fs::path find_iso(const fs::path& gamedata) {
    std::vector<fs::path> candidates;
    std::error_code ec;
    for (skate3::io::directory_iterator it(gamedata, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file()) candidates.push_back(it->path());
    std::stable_sort(candidates.begin(), candidates.end(), [](const fs::path& a, const fs::path& b) {
        auto iso = [](const fs::path& p) { auto e = skate3::io::name_text(p.extension()); for (auto& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return e == ".iso"; };
        return iso(a) && !iso(b);
    });
    for (const fs::path& p : candidates)
        if (skate3::assets::identify_container(p) == skate3::assets::ContainerKind::disc_image) return skate3::io::plain_path(p);
    return {};
}

// ==== xex reader ==== Only Title Update 3: another Skate 3 title update passes the image key check but maps another
// executable, and the game then fails on its first table ("Stats: truncated TU3 image", a tester's build 584196, 2026-12-08).
// Its delta patch header says which executable version it makes (xex::kSkate3Tu3).
inline bool is_skate3_tu3(const fs::path& xexp, const std::string& name, std::vector<std::string>& notes) {
    try {
        skate3::io::ifstream in(xexp, std::ios::binary);
        if (!in) {
            notes.push_back("title update " + name + " skipped: cannot be read");
            return false;
        }
        const auto versions = skate3::xex::patch_versions(skate3::io::read_rest(in));
        if (!versions) {
            notes.push_back("title update " + name + " skipped: not an XEX2 delta patch");
            return false;
        }
        if (versions->target != skate3::xex::kSkate3Tu3.target) {
            notes.push_back("title update " + name + " skipped: it makes game version " + skate3::xex::version_string(versions->target) +
                            ", Title Update 3 makes " + skate3::xex::version_string(skate3::xex::kSkate3Tu3.target));
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        notes.push_back("title update " + name + " skipped: " + e.what());
        return false;
    }
}
// The reason in an is_skate3_tu3 note ("title update X skipped: <reason>"), "" for any other note.
inline std::string tu3_skip_reason(const std::string& note) {
    const auto at = note.find(" skipped: ");
    return note.starts_with("title update ") && at != std::string::npos ? note.substr(at + 10) : std::string();
}

// ==== xex reader ==== `p` as the Skate 3 title update: a bare default.xexp -> p; a Skate 3 title-update package (mounted
// here) -> <p>\default.xexp. "" for anything else, and for a title update that is not Title Update 3 (with a note).
inline fs::path title_update_xexp(const fs::path& p, std::vector<std::string>& notes) {
    auto name = skate3::io::name_text(p.filename());
    for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::error_code ec;
    if (name == "default.xexp") {
        if (!skate3::io::is_regular_file(p, ec) || !is_skate3_tu3(p, skate3::io::name_text(p.filename()), notes)) return {};
        notes.push_back("title update " + skate3::io::name_text(p.filename()));
        return p;
    }
    if (skate3::assets::identify_container(p) != skate3::assets::ContainerKind::package) return {};
    try {
        const auto m = skate3::assets::mount_container(p);
        if (m.content_type != 0xB0000 || m.title_id != 0x454108E6 || !skate3::io::is_regular_file(p / "default.xexp", ec)) return {};
        if (!is_skate3_tu3(p / "default.xexp", m.display_name + " (" + skate3::io::name_text(p.filename()) + ")", notes)) return {};
        notes.push_back("title update " + m.display_name + " (" + skate3::io::name_text(p.filename()) + ")");
        return p / "default.xexp";
    } catch (const std::exception& e) {
        notes.push_back("package " + skate3::io::name_text(p.filename()) + " skipped: " + e.what());
        return {};
    }
}

inline void message_box(const std::string& text, bool error);

// ==== game files prompt ==== What the player is asked for when a game file is missing.
enum class Ask { iso, title_update, dlc };

// A file window for `what` (the DLC one takes several files). Empty = Cancel. Hidden runs never show it; the
// SKATE3_TEST_PICK_ISO / _TU / _DLC environment variables answer it instead (paths joined by '|', empty = Cancel).
inline std::vector<fs::path> ask_for_files(Ask what, bool hidden) {
    std::vector<fs::path> out;
#ifdef _WIN32
    const wchar_t* variable = what == Ask::iso ? L"SKATE3_TEST_PICK_ISO" : what == Ask::title_update ? L"SKATE3_TEST_PICK_TU" : L"SKATE3_TEST_PICK_DLC";
    std::wstring answer(32768, L'\0');
    SetLastError(ERROR_SUCCESS);
    const DWORD n = GetEnvironmentVariableW(variable, answer.data(), static_cast<DWORD>(answer.size()));
    if ((n > 0 && n < answer.size()) || (n == 0 && GetLastError() != ERROR_ENVVAR_NOT_FOUND)) {
        answer.resize(n);
        for (std::size_t start = 0; start < answer.size();) {
            const std::size_t bar = std::min(answer.find(L'|', start), answer.size());
            if (bar > start) out.emplace_back(answer.substr(start, bar - start));
            start = bar + 1;
        }
        return out;
    }
    if (hidden) return out;
    std::wstring buffer(1 << 16, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof ofn;
    ofn.lpstrFile = buffer.data();
    ofn.nMaxFile = static_cast<DWORD>(buffer.size());
    ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | OFN_HIDEREADONLY |
                (what == Ask::dlc ? OFN_ALLOWMULTISELECT : 0);
    if (what == Ask::iso) {
        ofn.lpstrFilter = L"Xbox 360 disc image (*.iso)\0*.iso\0All files (*.*)\0*.*\0";
        ofn.lpstrTitle = L"Skate 3: choose your Skate 3 (Xbox 360) disc image (ISO)";
    } else if (what == Ask::title_update) {
        ofn.lpstrFilter = L"All files (*.*)\0*.*\0";
        ofn.lpstrTitle = L"Skate 3: choose your Title Update 3 (TU_12K2276_000000C000000.00000000000O3 or default.xexp)";
    } else {
        ofn.lpstrFilter = L"All files (*.*)\0*.*\0";
        ofn.lpstrTitle = L"Skate 3: choose your Skate 3 DLC files (select them all; Cancel if you have none)";
    }
    if (!GetOpenFileNameW(&ofn)) return out;
    // One file: its full path. Several: the folder, then each name, '\0' between, "\0\0" at the end.
    const wchar_t* p = buffer.c_str();
    const std::wstring first = p;
    p += first.size() + 1;
    if (*p == L'\0') out.emplace_back(first);
    for (; *p; p += std::wcslen(p) + 1) out.push_back(fs::path(first) / p);
#else
    (void)what;
    (void)hidden;
#endif
    return out;
}

// gamedata\iso.txt: the path of the disc image the player chose (read where it is, not copied).
inline fs::path iso_note(const Layout& l) { return l.gamedata / "iso.txt"; }

inline fs::path remembered_iso(const Layout& l) {
    skate3::io::ifstream in(iso_note(l), std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.front() == '#') continue;
        const fs::path p = from_u8(line);
        return skate3::assets::identify_container(p) == skate3::assets::ContainerKind::disc_image ? skate3::io::plain_path(p) : fs::path{};
    }
    return {};
}

inline void remember_iso(const Layout& l, const fs::path& iso) {
    skate3::io::ofstream out(iso_note(l), std::ios::binary | std::ios::trunc);
    out << "# Your Skate 3 disc image, chosen when the game asked for it (the game reads it where it is).\r\n"
           "# Delete this file to choose another one, or put the ISO itself in this folder.\r\n";
    const auto s = iso.u8string();
    out.write(reinterpret_cast<const char*>(s.data()), static_cast<std::streamsize>(s.size()));
    out << "\r\n";
}

// `source` into `folder` under its own name: a hard link on the same drive, else a copy. Returns how, or throws.
inline std::string bring_in(const fs::path& source, const fs::path& folder) {
    std::error_code ec;
    skate3::io::create_directories(folder, ec);
    const fs::path dest = folder / source.filename();
    if (skate3::io::exists(dest, ec) && skate3::io::equivalent(dest, source, ec)) return "already there";
    skate3::io::remove(dest, ec);
#ifdef _WIN32
    if (CreateHardLinkW(skate3::io::long_path(dest).c_str(), skate3::io::long_path(source).c_str(), nullptr)) return "linked";
    // Another drive (or a file system without hard links): the plain Win32 copy of the file itself. skate3::io::copy_file
    // below sees a title update package that the check before this call has mounted (assets::mount_container) as a folder of
    // the mounted volume and fails with "no such file or directory", so a title update chosen from another drive stopped the
    // game with "Could not copy ... Is the disk full?" (found with the pop test build's standalone check, 2026-11-22).
    if (CopyFileW(skate3::io::long_path(source).c_str(), skate3::io::long_path(dest).c_str(), FALSE)) return "copied";
#endif
    ec.clear();
    if (skate3::io::copy_file(source, dest, fs::copy_options::overwrite_existing, ec) && !ec) return "copied";
    throw std::runtime_error("Could not copy " + skate3::io::name_text(source) + " into " + skate3::io::name_text(folder) + " (" + ec.message() + "). Is the disk full?");
}

// ==== xex reader ==== the title update next to the ISO (where make_playtest.py puts it); one in DLC\ is taken in prepare.
inline void find_title_update(Layout& l) {
    std::error_code ec;
    for (skate3::io::directory_iterator it(l.gamedata, ec), end; !ec && it != end && l.title_update.empty(); it.increment(ec))
        if (it->is_regular_file()) l.title_update = title_update_xexp(skate3::io::plain_path(it->path()), l.notes);
}

// The working files: gamedata's own folders and the pack unpacked into gamedata\cache\files, which becomes the working folder
// (the packed files' private\..., work\... and the game's own local\... resolve there). Also all `-controller` needs.
inline void prepare_files(Layout& l) {
    std::error_code ec;
    skate3::io::create_directories(l.profile, ec);
    skate3::io::create_directories(l.input_configs, ec);
    skate3::io::create_directories(l.files, ec);
    l.pack = read_pack(l.exe);
    if (l.pack) {
        const std::size_t written = sync_pack(l);
        l.notes.push_back("packed files: " + std::to_string(l.pack->files.size()) + " (" + std::to_string(written) + " unpacked now)");
    } else {
        l.notes.push_back("no packed files on this exe (a dev build): the working folder has only what the game makes");
    }
    fs::current_path(l.files);
}

// Mounts the game files and unpacks the pack; throws with a message for the player. `hidden`: never show a window.
inline void prepare(Layout& l, bool hidden = true) {
    if (!skate3::io::plain_name(l.gamedata)) // the game gets its folders as this PC's text: it would look for the saves and settings elsewhere
        throw std::runtime_error("The game cannot run from this folder:\n" + skate3::io::name_text(l.gamedata.parent_path()) +
                                 "\n\nA name in it has letters that this PC does not use. Move the game to another folder, for example C:\\Skate 3.");
    // ==== game files prompt ==== the disc image: in gamedata\, else the one remembered in gamedata\iso.txt, else asked for.
    l.iso = find_iso(l.gamedata);
    if (l.iso.empty()) {
        l.iso = remembered_iso(l);
        if (!l.iso.empty()) l.notes.push_back("disc image from gamedata\\iso.txt: " + skate3::io::name_text(l.iso));
    }
    bool chose_iso = false;
    std::error_code ec;
    for (;;) {
        if (l.iso.empty()) {
            const auto picked = ask_for_files(Ask::iso, hidden);
            if (picked.empty())
                throw std::runtime_error("Skate 3 needs your Skate 3 (Xbox 360) disc image (ISO).\n\nStart the game again and choose it, "
                                         "or put it in\n" + skate3::io::name_text(l.gamedata));
            l.iso = skate3::io::plain_path(picked.front());
            chose_iso = true;
        }
        std::string wrong;
        if (!skate3::io::plain_name(l.iso)) { // the game gets its path as this PC's text
            wrong = skate3::io::name_text(l.iso) + " cannot be opened: " +
                    (skate3::io::plain_name(l.iso.filename()) ? "a folder it is in has letters in its name that this PC does not use. Move it to another folder."
                                                              : "its name has letters this PC does not use. Rename it, for example to skate3.iso.");
        } else if (skate3::assets::identify_container(l.iso) != skate3::assets::ContainerKind::disc_image) {
            wrong = skate3::io::name_text(l.iso.filename()) + " is not an Xbox 360 disc image.";
        } else {
            const auto disc = skate3::assets::mount_container(l.iso);
            if (!skate3::io::is_regular_file(l.iso / "data" / "big" / "db.big", ec))
                wrong = skate3::io::name_text(l.iso.filename()) + " is an Xbox 360 disc image, but not Skate 3 (it has no data\\big\\db.big).";
            else
                l.notes.push_back("disc image " + skate3::io::name_text(l.iso.filename()) + " (" + std::to_string(disc.files) + " files)");
        }
        if (wrong.empty()) break;
        if (!chose_iso || hidden) throw std::runtime_error(wrong); // hidden: a test's answer would come back the same
        message_box(wrong + "\n\nChoose your Skate 3 (Xbox 360) disc image.", true);
        l.iso.clear();
    }
    if (chose_iso) {
        remember_iso(l, l.iso);
        l.notes.push_back("disc image chosen: " + skate3::io::name_text(l.iso) + " (remembered in gamedata\\iso.txt)");
    }
    find_title_update(l);
    // ==== game files prompt ==== no title update next to the ISO or in DLC\: asked for (on every start until there is one).
    const auto title_update_in_dlc = [&](std::vector<std::string>& notes) {
        std::error_code e;
        if (skate3::io::is_directory(l.dlc, e))
            for (skate3::io::directory_iterator it(l.dlc, e), end; !e && it != end; it.increment(e))
                if (it->is_regular_file() && !title_update_xexp(skate3::io::plain_path(it->path()), notes).empty()) return true;
        return false;
    };
    constexpr const char* kChooseTu3 = "\n\nChoose your Title Update 3 (TU_12K2276_000000C000000.00000000000O3, or a default.xexp).";
    // A title update that is there but is not TU3: say why before asking for the right one.
    std::vector<std::string> dlc_notes;
    if (l.title_update.empty() && !title_update_in_dlc(dlc_notes) && !hidden) {
        dlc_notes.insert(dlc_notes.begin(), l.notes.begin(), l.notes.end());
        for (const auto& note : dlc_notes)
            if (const auto reason = tu3_skip_reason(note); !reason.empty()) {
                message_box("Your " + note.substr(0, note.find(" skipped: ")) + " is not Skate 3's Title Update 3: " + reason + "." +
                            kChooseTu3, true);
                break;
            }
    }
    std::vector<std::string> unused;
    while (l.title_update.empty() && !title_update_in_dlc(unused)) {
        const auto picked = ask_for_files(Ask::title_update, hidden);
        if (picked.empty()) break; // the message below
        std::vector<std::string> notes;
        if (title_update_xexp(skate3::io::plain_path(picked.front()), notes).empty()) {
            l.notes.push_back("chosen title update " + skate3::io::name_text(picked.front()) + " is not Skate 3's Title Update 3");
            if (hidden) break; // a test's answer would come back the same
            const auto reason = notes.empty() ? std::string() : tu3_skip_reason(notes.back());
            message_box(skate3::io::name_text(picked.front().filename()) + " is not Skate 3's Title Update 3" + (reason.empty() ? std::string() : ": " + reason) +
                        "." + kChooseTu3, true);
            continue;
        }
        l.notes.push_back("title update chosen: " + skate3::io::name_text(picked.front()) + " (" + bring_in(picked.front(), l.gamedata) + " into gamedata)");
        find_title_update(l);
    }
    // ==== game files prompt ==== right after the ISO was chosen: the DLC (any number; Cancel = none).
    if (chose_iso)
        for (const fs::path& p : ask_for_files(Ask::dlc, hidden)) {
            if (skate3::assets::identify_container(p) != skate3::assets::ContainerKind::package) {
                l.notes.push_back("chosen DLC " + skate3::io::name_text(p.filename()) + " skipped: not an Xbox 360 package");
                continue;
            }
            l.notes.push_back("DLC chosen: " + skate3::io::name_text(p) + " (" + bring_in(p, l.dlc) + " into gamedata\\DLC)");
        }
    ec.clear();
    std::size_t packs = 0;
    if (skate3::io::is_directory(l.dlc, ec))
        for (skate3::io::directory_iterator it(l.dlc, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file() && !it->is_directory()) continue;
            const fs::path p = skate3::io::plain_path(it->path());
            if (skate3::assets::identify_container(p) != skate3::assets::ContainerKind::package) continue;
            try {
                const auto m = skate3::assets::mount_container(p);
                if (m.content_type == 0xB0000) { // ==== xex reader ==== a title update, not DLC
                    if (l.title_update.empty()) l.title_update = title_update_xexp(p, l.notes);
                    continue;
                }
                ++packs;
                l.notes.push_back("DLC " + m.display_name + " (" + skate3::io::name_text(p.filename()) + ")" +
                                  (m.title_id != 0x454108E6 ? " - not a Skate 3 package, ignored by the game" : ""));
            } catch (const std::exception& e) {
                l.notes.push_back("DLC " + skate3::io::name_text(p.filename()) + " skipped: " + e.what());
            }
        }
    l.notes.push_back(std::to_string(packs) + " DLC package(s) in " + skate3::io::name_text(l.dlc));
    if (l.title_update.empty())
        throw std::runtime_error("Skate 3 needs its Title Update 3 (the menus, scoring and music come from it).\n\nStart the game "
                                 "again and choose it (TU_12K2276_000000C000000.00000000000O3, or a default.xexp), or put it in\n" +
                                 skate3::io::name_text(l.gamedata));
    skate3::game_files::set_disc(l.iso, l.dlc, l.title_update);
    prepare_files(l);
}

// The game's own arguments for the playtest (what launch.bat passed), then the ones the exe was given.
inline std::vector<std::string> arguments(const Layout& l, int argc, char** argv) {
    // The game reads its arguments in the code page Windows gives a console program (as launch.bat passed them).
    const auto u8 = &skate3::io::name_text;
    std::vector<std::string> args{u8(l.exe), "retail", "University.skate", "--physical-skater",
                                  "--game-data", u8(l.iso / "data" / "big"),
                                  "--dlc-dir", u8(l.dlc),
                                  "--profile-dir", u8(l.profile),
                                  "--career-progress-save", u8(l.profile / "career-progress.s3host"),
                                  "--input-configs", u8(l.input_configs)};
    // config.ini next to the exe, unless the start names its own (a .TESTING BUILDS launcher passes the shared one).
    bool own_config = false;
    for (int i = 1; i < argc; ++i) own_config = own_config || std::string_view(argv[i]) == "--config";
    if (!own_config) { args.push_back("--config"); args.push_back(u8(l.config)); }
    if (l.pack && l.pack->build_id != "0") { args.push_back("--build-id"); args.push_back(l.pack->build_id); }
    for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
    return args;
}

// stdout / stderr -> gamedata\last_run.log (overwritten each run), unless the caller already redirected them.
inline void redirect_output(const Layout& l) {
#ifdef _WIN32
    const DWORD type = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE));
    if (type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE) return; // a test run that captures the output itself
    FILE* out = nullptr;
    if (_wfreopen_s(&out, skate3::io::long_path(l.log).c_str(), L"w", stdout) != 0 || !out) return;
    if (_fileno(stderr) >= 0) _dup2(_fileno(stdout), _fileno(stderr));
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 16);
    std::cout.clear();
    std::cerr.clear();
    // The game is a windowed program (/SUBSYSTEM:WINDOWS): its stderr has no descriptor, so the _dup2 above did nothing and every
    // std::cerr line (the run's "ERROR: ..." among them) was lost; a tester's log ended with no reason (2026-12-03). std::cerr writes
    // through std::cout's buffer now: into the log, in order with the rest.
    std::cerr.rdbuf(std::cout.rdbuf());
#endif
}

inline void message_box(const std::string& text, bool error) {
#ifdef _WIN32
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), n);
    MessageBoxW(nullptr, wide.c_str(), L"Skate 3", MB_OK | (error ? MB_ICONERROR : MB_ICONINFORMATION) | MB_SETFOREGROUND);
#else
    std::cerr << text << '\n';
#endif
}

// The graphics driver's Vulkan loader (linked delay-loaded in the playtest build, so a PC without it gets this message
// instead of Windows' missing-DLL box).
inline bool vulkan_available() {
#ifdef _WIN32
    if (HMODULE m = LoadLibraryW(L"vulkan-1.dll")) { FreeLibrary(m); return true; }
    return false;
#else
    return true;
#endif
}

} // namespace playtest_layout
