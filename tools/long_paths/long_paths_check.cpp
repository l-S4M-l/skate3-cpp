// Long-path check for the shipped runtime code (research/LONG_PATHS.md).
//
//   skate3_long_paths_check <repo root>          report raw opens (exit 1 if any): the long_paths_runtime_opens test
//   skate3_long_paths_check <repo root> --fix    rewrite them to skate3::io (platform/include/skate3/io/long_path.hpp)
//
// Windows refuses a path over 260 characters unless it is an extended-length "\\?\" path. The game and the controller
// config app open files through skate3::io, which makes every path "\\?\" absolute at the open. This tool finds what
// does not:
//   - std::ifstream / std::ofstream / std::fstream objects (not references / pointers / static members),
//   - std::filesystem (or `fs::` where the file aliases it) calls that touch the disk (exists, is_regular_file,
//     file_size, rename, directory_iterator, ...),
//   - Win32 / CRT file calls (CreateFileW, MoveFileExW, _wfopen, fopen, ...) whose line has no long_path(.
// --fix rewrites the first two to the skate3::io names (same arguments) and adds the include; the third is reported
// only (wrap the path argument as skate3::io::long_path(p).c_str()). Run --fix after merging a branch that adds plain
// opens. Scope: the folders compiled into skate3_deck_viewer and skate3_controller_config, minus tests and probes.
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

constexpr std::array scope_dirs{
    "src", "include", "assets/src", "assets/include",
    "animation/common/include", "animation/data/src", "animation/data/include", "animation/graph/src",
    "animation/graph/include", "animation/playback/src", "animation/playback/include", "animation/input/src",
    "animation/input/include", "animation/host/src", "animation/host/include",
    "missions/src", "missions/include", "renderer/src", "renderer/include",
    "viewer/src", "viewer/include", "viewer/examples", "tools/deck_viewer", "tools/controller_config",
};
// Not in the shipped exes: research labs, the standalone collision / startup viewers and the physics demo.
constexpr std::array skipped_files{
    "src/main.cpp", "viewer/src/main.cpp", "viewer/src/startup_preview.cpp", "viewer/src/startup_movie.hpp",
    "viewer/examples/physics_debug_demo.cpp",
};
// Win32 calls on device paths (HID interfaces) and named pipes (Discord's \\.\pipe\discord-ipc-N), not files.
constexpr std::array win32_exempt_files{"src/input/hid_win32.cpp", "tools/deck_viewer/discord_presence.hpp"};

constexpr std::array stream_types{"ifstream", "ofstream", "fstream"};
constexpr std::array disk_ops{
    "exists", "is_regular_file", "is_directory", "status", "file_size", "last_write_time", "create_directory",
    "create_directories", "remove", "remove_all", "rename", "copy_file", "equivalent",
};
constexpr std::array iterator_types{"directory_iterator", "recursive_directory_iterator"};
constexpr std::array win32_calls{
    "CreateFileW", "CreateFileA", "CreateFile2", "MoveFileExW", "MoveFileW", "ReplaceFileW", "DeleteFileW", "CopyFileW",
    "CopyFileExW", "GetFileAttributesW", "GetFileAttributesExW", "SetFileAttributesW", "FindFirstFileW",
    "FindFirstFileExW", "CreateDirectoryW", "RemoveDirectoryW", "_wfopen", "_wfopen_s", "_wfsopen", "fopen",
    "fopen_s", "_fsopen",
};

bool ident(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// The token at `pos` continues a longer name: an identifier character before it, or a "::" qualifier (x::std::...).
// A single ':' (range-for, label, ternary) does not count.
bool qualified_or_inside(const std::string& text, std::size_t pos) {
    if (pos == 0) return false;
    if (ident(text[pos - 1])) return true;
    return pos >= 2 && text[pos - 1] == ':' && text[pos - 2] == ':';
}

bool source_file(const fs::path& p) {
    const auto ext = p.extension().string();
    return ext == ".cpp" || ext == ".hpp" || ext == ".h" || ext == ".inl" || ext == ".cc";
}

bool test_file(const std::string& rel) {
    if (rel.find("/tests/") != std::string::npos) return true;
    for (const std::string_view suffix : {"_tests.cpp", "_test.cpp", "_vs_rust.cpp", "_probe.cpp", "_tests.hpp"})
        if (rel.size() >= suffix.size() && rel.compare(rel.size() - suffix.size(), suffix.size(), suffix) == 0) return true;
    return false;
}

// True when `pos` is inside a // comment or a string / char literal of its line (good enough for these tokens).
bool in_comment_or_string(const std::string& text, std::size_t pos) {
    std::size_t line = text.rfind('\n', pos == 0 ? 0 : pos - 1);
    line = line == std::string::npos ? 0 : line + 1;
    bool str = false, chr = false;
    for (std::size_t i = line; i < pos; ++i) {
        const char c = text[i];
        if ((str || chr) && c == '\\') { ++i; continue; }
        if (!chr && c == '"') str = !str;
        else if (!str && c == '\'' && !(i > line && ident(text[i - 1]) && i + 1 < pos && ident(text[i + 1]))) chr = !chr; // 1'000
        else if (!str && !chr && c == '/' && i + 1 < text.size() && text[i + 1] == '/') return true;
    }
    return str || chr;
}

std::size_t line_of(const std::string& text, std::size_t pos) { return 1 + static_cast<std::size_t>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(pos), '\n')); }

std::string line_text(const std::string& text, std::size_t pos) {
    std::size_t b = text.rfind('\n', pos == 0 ? 0 : pos - 1);
    b = b == std::string::npos ? 0 : b + 1;
    std::size_t e = text.find('\n', pos);
    if (e == std::string::npos) e = text.size();
    std::string s = text.substr(b, e - b);
    if (s.size() > 160) s = s.substr(0, 160) + "...";
    return s;
}

struct Finding { std::size_t pos; std::size_t length; std::string replacement; std::string what; };

bool has_fs_alias(const std::string& text) {
    for (std::size_t p = text.find("namespace fs"); p != std::string::npos; p = text.find("namespace fs", p + 1)) {
        std::size_t i = p + 12;
        while (i < text.size() && text[i] == ' ') ++i;
        if (i < text.size() && text[i] == '=') {
            ++i;
            while (i < text.size() && text[i] == ' ') ++i;
            if (text.compare(i, 15, "std::filesystem") == 0) return true;
        }
    }
    return false;
}

std::vector<Finding> scan(const std::string& text, bool win32_exempt) {
    std::vector<Finding> found;
    const bool fs_alias = has_fs_alias(text);
    auto next_non_space = [&](std::size_t i) { while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i; return i; };
    // std::ifstream / ofstream / fstream objects.
    for (const std::string_view type : stream_types) {
        const std::string token = "std::" + std::string(type);
        for (std::size_t p = text.find(token); p != std::string::npos; p = text.find(token, p + 1)) {
            const std::size_t end = p + token.size();
            if (qualified_or_inside(text, p)) continue;
            if (end < text.size() && ident(text[end])) continue;
            const std::size_t n = next_non_space(end);
            if (n < text.size() && (text[n] == '&' || text[n] == '*' || (text[n] == ':' && n + 1 < text.size() && text[n + 1] == ':'))) continue;
            if (in_comment_or_string(text, p)) continue;
            found.push_back({p, token.size(), "skate3::io::" + std::string(type), token});
        }
    }
    // std::filesystem:: / fs:: disk operations and directory iterators.
    for (const std::string_view prefix : {std::string_view("std::filesystem::"), std::string_view("fs::")}) {
        if (prefix == "fs::" && !fs_alias) continue;
        for (std::size_t p = text.find(prefix); p != std::string::npos; p = text.find(prefix, p + 1)) {
            if (qualified_or_inside(text, p)) continue;
            const std::size_t name = p + prefix.size();
            std::size_t e = name;
            while (e < text.size() && ident(text[e])) ++e;
            const std::string op = text.substr(name, e - name);
            const bool is_op = std::find(disk_ops.begin(), disk_ops.end(), op) != disk_ops.end();
            const bool is_iter = std::find(iterator_types.begin(), iterator_types.end(), op) != iterator_types.end();
            if (!is_op && !is_iter) continue;
            if (is_op) { const std::size_t n = next_non_space(e); if (n >= text.size() || text[n] != '(') continue; }
            if (in_comment_or_string(text, p)) continue;
            found.push_back({p, prefix.size(), "skate3::io::", std::string(prefix) + op});
        }
    }
    // Win32 / CRT opens: the path argument must go through long_path (reported only).
    if (!win32_exempt) {
        for (const std::string_view call : win32_calls) {
            for (std::size_t p = text.find(call); p != std::string::npos; p = text.find(call, p + 1)) {
                const std::size_t end = p + call.size();
                if (qualified_or_inside(text, p) && !(p >= 5 && text.compare(p - 5, 5, "std::") == 0)) continue;
                if (end < text.size() && ident(text[end])) continue;
                const std::size_t n = next_non_space(end);
                if (n >= text.size() || text[n] != '(') continue;
                if (in_comment_or_string(text, p)) continue;
                if (line_text(text, p).find("long_path(") != std::string::npos) continue;
                found.push_back({p, 0, {}, std::string(call) + " without long_path"});
            }
        }
    }
    std::sort(found.begin(), found.end(), [](const Finding& a, const Finding& b) { return a.pos < b.pos; });
    return found;
}

// Where to add the include: after the first #include at preprocessor depth 0 (a .cpp file's own header stays first),
// else after #pragma once, else the top.
std::size_t include_position(const std::string& text) {
    int depth = 0;
    std::size_t after_pragma = std::string::npos;
    for (std::size_t b = 0; b < text.size();) {
        std::size_t e = text.find('\n', b);
        if (e == std::string::npos) e = text.size();
        std::string_view line(text.data() + b, e - b);
        const auto first = line.find_first_not_of(" \t");
        if (first != std::string_view::npos && line[first] == '#') {
            std::string_view d = line.substr(first + 1);
            d.remove_prefix(std::min(d.find_first_not_of(" \t"), d.size()));
            if (d.starts_with("if")) ++depth;
            else if (d.starts_with("endif")) --depth;
            else if (d.starts_with("include") && depth == 0) return std::min(e + 1, text.size());
            else if (d.starts_with("pragma once")) after_pragma = e + 1;
        }
        b = e + 1;
    }
    return after_pragma == std::string::npos ? 0 : std::min(after_pragma, text.size());
}

std::string read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: skate3_long_paths_check <repo root> [--fix]\n";
        return 2;
    }
    const fs::path root = argv[1];
    const bool fix = argc > 2 && std::string_view(argv[2]) == "--fix";
    std::size_t files = 0, raw = 0, fixed = 0, manual = 0;
    for (const char* dir : scope_dirs) {
        const fs::path base = root / dir;
        if (!fs::is_directory(base)) continue;
        std::vector<fs::path> paths;
        for (auto it = fs::recursive_directory_iterator(base); it != fs::recursive_directory_iterator(); ++it) {
            if (it->is_directory() && (it->path().filename() == "generated" || it->path().filename() == "tests" || it->is_symlink())) {
                it.disable_recursion_pending();
                continue;
            }
            if (it->is_regular_file() && source_file(it->path())) paths.push_back(it->path());
        }
        std::sort(paths.begin(), paths.end());
        for (const auto& path : paths) {
            const std::string rel = fs::relative(path, root).generic_string();
            if (test_file(rel) || std::find(skipped_files.begin(), skipped_files.end(), rel) != skipped_files.end()) continue;
            // src/ also covers the sub-folders handled as their own scope entries; scan each file once.
            if (std::string_view(dir) == "src" && rel.find('/', 4) != std::string::npos && !rel.starts_with("src/input/")) continue;
            ++files;
            const bool exempt = std::find(win32_exempt_files.begin(), win32_exempt_files.end(), rel) != win32_exempt_files.end();
            std::string text = read_file(path);
            const auto found = scan(text, exempt);
            if (found.empty()) continue;
            std::size_t rewritable = 0;
            for (const auto& f : found) {
                if (f.length == 0) {
                    ++manual;
                    std::cout << rel << ":" << line_of(text, f.pos) << ": " << f.what << ": " << line_text(text, f.pos) << "\n";
                } else {
                    ++rewritable;
                    if (!fix) std::cout << rel << ":" << line_of(text, f.pos) << ": " << f.what << " -> skate3::io\n";
                }
            }
            raw += rewritable;
            if (!fix || rewritable == 0) continue;
            for (auto f = found.rbegin(); f != found.rend(); ++f)
                if (f->length != 0) text.replace(f->pos, f->length, f->replacement);
            if (text.find("skate3/io/long_path.hpp") == std::string::npos) {
                const std::string eol = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
                const std::size_t at = include_position(text);
                const bool needs_break = at > 0 && text[at - 1] != '\n';
                text.insert(at, (needs_break ? eol : std::string()) + "#include \"skate3/io/long_path.hpp\"" + eol);
            }
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out << text;
            fixed += rewritable;
            std::cout << "fixed " << rewritable << " in " << rel << "\n";
        }
    }
    std::cout << files << " runtime files; " << (fix ? fixed : raw) << (fix ? " opens rewritten to skate3::io" : " plain opens")
              << "; " << manual << " Win32/CRT opens without long_path\n";
    if (files == 0) {
        std::cerr << "no runtime sources under " << root.string() << "\n";
        return 2;
    }
    return (fix ? manual : raw + manual) == 0 ? 0 : 1;
}
