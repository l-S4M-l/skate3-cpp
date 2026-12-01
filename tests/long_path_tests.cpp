// skate3::io (platform/include/skate3/io/long_path.hpp): files open, list, rename and stat at any folder depth.
// Builds a folder chain under the temp folder whose files are over 300 characters long (Windows' MAX_PATH is 260) and
// runs every wrapper on it, by absolute path and relative to a working directory inside the chain.
#include "skate3/io/long_path.hpp"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace {

namespace fs = std::filesystem;
int failures = 0;

void check(bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

std::string read_all(skate3::io::ifstream& in) { return {std::istreambuf_iterator<char>(in), {}}; }

} // namespace

int main() {
    using namespace skate3;
#ifdef _WIN32
    // long_path() forms.
    check(io::long_path(fs::path()).empty(), "empty path stays empty");
    check(io::long_path(LR"(\\?\C:\a\b)").native() == LR"(\\?\C:\a\b)", "\\\\?\\ path unchanged");
    check(io::long_path(LR"(\\.\pipe\x)").native() == LR"(\\.\pipe\x)", "device path unchanged");
    check(io::long_path(L"C:/a/./b/../c.txt").native() == LR"(\\?\C:\a\c.txt)", "absolute path normalised and prefixed");
    check(io::long_path(LR"(\\server\share\d\f.txt)").native() == LR"(\\?\UNC\server\share\d\f.txt)", "UNC path");
    check(io::plain_path(LR"(\\?\UNC\server\share\d)").native() == LR"(\\server\share\d)", "plain_path UNC");
    check(io::plain_path(LR"(\\?\C:\a\b)").native() == LR"(C:\a\b)", "plain_path drive");
    check(io::plain_path(L"rel/x").native() == L"rel/x", "plain_path leaves ordinary paths");
    const fs::path cwd_before = fs::current_path();
    check(io::long_path(L"x/y.txt").native() == L"\\\\?\\" + (cwd_before / L"x\\y.txt").native(), "relative path resolved against the working directory");
#endif

    // A chain of 40-character folders: the file at its end is over 300 characters long.
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const fs::path base = fs::temp_directory_path() / ("skate3_long_path_test_" + stamp);
    fs::path deep = base;
    const std::string segment(40, 'd');
    while (deep.native().size() < 180) deep /= segment;
    const fs::path chain_end = deep;                  // < 260: the working directory can be set here
    for (int i = 0; i < 3; ++i) deep /= segment;      // > 300
    const fs::path file = deep / "game_data_file.bin";
    std::cout << "deep file: " << file.native().size() << " characters\n";
    check(file.native().size() > 300, "test file is over 300 characters");

    // The plain std calls fail here unless the machine opted in to long paths (registry + manifest): informational.
    {
        std::error_code ec;
        fs::create_directories(deep, ec);
        std::cout << "std::filesystem::create_directories on the plain path: " << (ec ? "failed (" + ec.message() + ")" : std::string("ok (long paths enabled)")) << "\n";
    }

    check(io::create_directories(deep), "create_directories");
    check(io::is_directory(deep), "is_directory");
    {
        io::ofstream out(file, std::ios::binary | std::ios::trunc);
        check(static_cast<bool>(out), "ofstream opens");
        out << "skate3";
    }
    check(io::exists(file), "exists");
    check(io::is_regular_file(file), "is_regular_file");
    check(io::file_size(file) == 6, "file_size");
    {
        io::ifstream in(file, std::ios::binary);
        check(read_all(in) == "skate3", "ifstream reads it back");
        io::ifstream later;
        later.open(file, std::ios::binary);
        check(read_all(later) == "skate3", "ifstream::open");
    }
    {
        io::fstream both(file, std::ios::in | std::ios::out | std::ios::binary);
        check(static_cast<bool>(both), "fstream opens");
    }
    const auto time = io::last_write_time(file);
    io::last_write_time(file, time);
    check(io::last_write_time(file) == time, "last_write_time");
    const fs::path renamed = deep / "renamed.bin";
    io::rename(file, renamed);
    check(!io::exists(file) && io::exists(renamed), "rename");
    const fs::path copy = deep / "copy.bin";
    check(io::copy_file(renamed, copy, fs::copy_options::overwrite_existing), "copy_file");
    check(io::equivalent(renamed, renamed) && !io::equivalent(renamed, copy), "equivalent");
    check(io::status(copy).type() == fs::file_type::regular, "status");

    std::vector<std::string> names;
    for (const auto& entry : io::directory_iterator(deep)) {
        names.push_back(entry.path().filename().string());
        check(entry.is_regular_file(), "listed entry stats");
        io::ifstream in(entry.path(), std::ios::binary);
        check(read_all(in) == "skate3", "listed entry opens");
        check(io::plain_path(entry.path()).native().find(L"\\\\?\\") == std::wstring::npos, "plain_path of an entry");
    }
    check(names.size() == 2, "directory_iterator lists both files");
    std::size_t recursive = 0;
    for (io::recursive_directory_iterator it(base), end; it != end; ++it) recursive += it->is_regular_file() ? 1 : 0;
    check(recursive == 2, "recursive_directory_iterator");
    std::error_code ec;
    io::directory_iterator missing(deep / "missing", ec);
    check(static_cast<bool>(ec) && missing == io::directory_iterator(), "directory_iterator error_code");

#ifdef _WIN32
    // Relative to a working directory inside the chain (what the game does: it runs from _internal and opens
    // private\... relative to it), plus the Win32 calls the game makes with long_path().
    fs::current_path(chain_end);
    fs::path relative;
    for (auto it = std::next(deep.begin(), std::distance(chain_end.begin(), chain_end.end())); it != deep.end(); ++it) relative /= *it;
    relative /= "copy.bin";
    check((fs::current_path() / relative).native().size() > 300, "relative test path resolves over 300 characters");
    {
        io::ifstream in(relative, std::ios::binary);
        check(read_all(in) == "skate3", "relative ifstream");
    }
    check(io::exists(relative) && io::file_size(relative) == 6, "relative exists / file_size");
    const fs::path moved = relative.parent_path() / "moved.bin";
    check(MoveFileExW(io::long_path(relative).c_str(), io::long_path(moved).c_str(), MOVEFILE_REPLACE_EXISTING) != 0, "MoveFileExW");
    const HANDLE h = CreateFileW(io::long_path(moved).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(h != INVALID_HANDLE_VALUE, "CreateFileW");
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    fs::current_path(cwd_before);
#endif

    check(io::remove(renamed), "remove");
    check(io::remove_all(base) >= 1 && !io::exists(base), "remove_all");
    if (failures == 0) std::cout << "long path io: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
