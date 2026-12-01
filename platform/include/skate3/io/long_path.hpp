#pragma once
// Opening files at any folder depth on Windows.
//
// Windows limits a path to MAX_PATH (260 characters) unless the path is an extended-length "\\?\" path, or the machine
// has the LongPathsEnabled registry switch AND the exe declares longPathAware in its manifest (the deck viewer and the
// controller config app do, tools/long_paths/long_path_aware.manifest; testers cannot be asked to change the registry). A playtest unzipped under
// Downloads\...\... puts its deepest files (the game data's DLC locator textures, the installation's animation graphs)
// over 260 characters, and the plain opens then fail without a message.
//
// skate3::io::long_path() turns any path (relative to the working directory, or absolute) into its absolute "\\?\" form,
// which Windows opens at any length (up to 32,767 characters). The stream types and filesystem functions below are
// drop-in replacements for the std ones that apply it at the open: callers keep their ordinary paths (and log them as
// before), only the call into Windows changes. On other platforms everything forwards unchanged.
//
// ==== iso playtest ==== The same functions also see inside the player's disc image and DLC packages once they are
// mounted (virtual_files.hpp): "<...>\skate 3.iso\data\big\db.big" opens, stats and lists like a real file, read only.
//
// Rule for runtime code (checked by the long_paths_runtime_opens test, tools/long_paths_check.py): open, test and list
// files through skate3::io, and pass long_path(p).c_str() to Win32 file calls (CreateFileW, MoveFileExW, ...).
// research/LONG_PATHS.md has the details.
#include "skate3/io/virtual_files.hpp"

#include <algorithm>
#include <compare>
#include <cstddef>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace skate3::io {

namespace fs = std::filesystem;

// The absolute extended-length form of `path` ("\\?\C:\...", "\\?\UNC\server\share\..."), or `path` unchanged when it
// is empty, already a "\\?\" / "\\.\" device path, or cannot be made absolute. GetFullPathNameW (std::filesystem::
// absolute) resolves the working directory, "." / ".." and '/' separators first: a "\\?\" path is passed to the file
// system as written.
inline fs::path long_path(const fs::path& path) {
#ifdef _WIN32
    const std::wstring& text = path.native();
    if (text.empty()) return path;
    if (text.starts_with(L"\\\\?\\") || text.starts_with(L"\\\\.\\") || text.starts_with(L"\\??\\")) return path;
    std::error_code ec;
    const fs::path full = fs::absolute(path, ec);
    if (ec) return path;
    const std::wstring& f = full.native();
    if (f.size() >= 3 && f[1] == L':' && f[2] == L'\\') return fs::path(L"\\\\?\\" + f);
    if (f.starts_with(L"\\\\") && f.size() > 2 && f[2] != L'?' && f[2] != L'.') return fs::path(L"\\\\?\\UNC\\" + f.substr(2));
    return path;
#else
    return path;
#endif
}

// The ordinary form of a path long_path() made (the "\\?\" prefix removed), e.g. for a log line or for comparing a
// directory listing's entry with a plain path.
inline fs::path plain_path(const fs::path& path) {
#ifdef _WIN32
    const std::wstring& text = path.native();
    if (text.starts_with(L"\\\\?\\UNC\\")) return fs::path(L"\\\\" + text.substr(8));
    if (text.starts_with(L"\\\\?\\") && text.size() >= 6 && text[5] == L':') return fs::path(text.substr(4));
#endif
    return path;
}

namespace detail {
// The mounted containers' answer for `p`, when `p` is one or lies inside one.
inline bool virtual_stat(const fs::path& p, VirtualFiles::Stat& out) {
    const VirtualFiles* layer = virtual_files();
    return layer && !p.empty() && layer->stat(long_path(p), out);
}
inline bool is_virtual(const fs::path& p) {
    VirtualFiles::Stat st;
    return virtual_stat(p, st);
}
// Opens a mounted file: true when `p` is inside a container (buf = nullptr when it has no such file).
inline bool virtual_open(const fs::path& p, std::unique_ptr<std::streambuf>& buf) {
    const VirtualFiles* layer = virtual_files();
    return layer && !p.empty() && layer->open(long_path(p), buf);
}
inline fs::file_status virtual_status(const VirtualFiles::Stat& st) {
    return fs::file_status(!st.exists ? fs::file_type::not_found : st.directory ? fs::file_type::directory : fs::file_type::regular,
                           fs::perms::owner_read | fs::perms::group_read | fs::perms::others_read |
                               (st.directory ? fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec : fs::perms::none));
}
[[noreturn]] inline void virtual_fail(const char* what, const fs::path& p, std::errc e) {
    throw fs::filesystem_error(what, p, std::make_error_code(e));
}
} // namespace detail

// std::ifstream / std::ofstream / std::fstream that open long_path(p). Inside a mounted container the stream reads the
// container through its own buffer (is_open() and the stream state behave as for a file; writing there fails).
class ifstream : public std::ifstream {
public:
    ifstream() = default;
    explicit ifstream(const fs::path& p, std::ios_base::openmode mode = std::ios_base::in) { open(p, mode); }
    ifstream(ifstream&& other) noexcept : std::ifstream(std::move(other)), virtual_(std::move(other.virtual_)) { attach(); }
    ifstream& operator=(ifstream&& other) noexcept {
        std::ifstream::operator=(std::move(other));
        virtual_ = std::move(other.virtual_);
        attach();
        return *this;
    }
    void open(const fs::path& p, std::ios_base::openmode mode = std::ios_base::in) {
        if (is_open()) { setstate(std::ios_base::failbit); return; }
        if (detail::virtual_open(p, virtual_)) {
            if (virtual_) { attach(); clear(); }
            else setstate(std::ios_base::failbit);
            return;
        }
        std::ifstream::open(long_path(p), mode);
    }
    bool is_open() const { return virtual_ ? true : std::ifstream::is_open(); }
    void close() {
        if (!virtual_) { std::ifstream::close(); return; }
        set_rdbuf(std::ifstream::rdbuf());
        virtual_.reset();
    }
private:
    void attach() { if (virtual_) set_rdbuf(virtual_.get()); }
    std::unique_ptr<std::streambuf> virtual_;
};
class ofstream : public std::ofstream {
public:
    ofstream() = default;
    explicit ofstream(const fs::path& p, std::ios_base::openmode mode = std::ios_base::out) { open(p, mode); }
    void open(const fs::path& p, std::ios_base::openmode mode = std::ios_base::out) {
        if (detail::is_virtual(p)) { setstate(std::ios_base::failbit); return; } // a disc image is read only
        std::ofstream::open(long_path(p), mode);
    }
};
class fstream : public std::fstream {
public:
    fstream() = default;
    explicit fstream(const fs::path& p, std::ios_base::openmode mode = std::ios_base::in | std::ios_base::out) { open(p, mode); }
    fstream(fstream&& other) noexcept : std::fstream(std::move(other)), virtual_(std::move(other.virtual_)) { attach(); }
    fstream& operator=(fstream&& other) noexcept {
        std::fstream::operator=(std::move(other));
        virtual_ = std::move(other.virtual_);
        attach();
        return *this;
    }
    void open(const fs::path& p, std::ios_base::openmode mode = std::ios_base::in | std::ios_base::out) {
        if (is_open()) { setstate(std::ios_base::failbit); return; }
        if (detail::is_virtual(p)) {
            // Read only: an input-only open reads the container, anything that writes fails.
            if ((mode & (std::ios_base::out | std::ios_base::app | std::ios_base::trunc)) || !detail::virtual_open(p, virtual_) || !virtual_)
                setstate(std::ios_base::failbit);
            else { attach(); clear(); }
            return;
        }
        std::fstream::open(long_path(p), mode);
    }
    bool is_open() const { return virtual_ ? true : std::fstream::is_open(); }
    void close() {
        if (!virtual_) { std::fstream::close(); return; }
        set_rdbuf(std::fstream::rdbuf());
        virtual_.reset();
    }
private:
    void attach() { if (virtual_) set_rdbuf(virtual_.get()); }
    std::unique_ptr<std::streambuf> virtual_;
};

// The std::filesystem operations that touch the disk, applied to long_path(p) (or answered by the mounted containers).
// The file_status overloads (no disk access) are forwarded so `exists(entry.status())` etc. keep working after the
// std:: -> skate3::io:: swap.
inline bool exists(fs::file_status s) noexcept { return fs::exists(s); }
inline bool exists(const fs::path& p) {
    VirtualFiles::Stat st;
    if (detail::virtual_stat(p, st)) return st.exists;
    return fs::exists(long_path(p));
}
inline bool exists(const fs::path& p, std::error_code& ec) {
    VirtualFiles::Stat st;
    if (detail::virtual_stat(p, st)) { ec.clear(); return st.exists; }
    return fs::exists(long_path(p), ec);
}
inline bool is_regular_file(fs::file_status s) noexcept { return fs::is_regular_file(s); }
inline bool is_regular_file(const fs::path& p) {
    VirtualFiles::Stat st;
    if (detail::virtual_stat(p, st)) return st.exists && !st.directory;
    return fs::is_regular_file(long_path(p));
}
inline bool is_regular_file(const fs::path& p, std::error_code& ec) {
    VirtualFiles::Stat st;
    if (detail::virtual_stat(p, st)) { ec.clear(); return st.exists && !st.directory; }
    return fs::is_regular_file(long_path(p), ec);
}
inline bool is_directory(fs::file_status s) noexcept { return fs::is_directory(s); }
inline bool is_directory(const fs::path& p) {
    VirtualFiles::Stat st;
    if (detail::virtual_stat(p, st)) return st.exists && st.directory;
    return fs::is_directory(long_path(p));
}
inline bool is_directory(const fs::path& p, std::error_code& ec) {
    VirtualFiles::Stat st;
    if (detail::virtual_stat(p, st)) { ec.clear(); return st.exists && st.directory; }
    return fs::is_directory(long_path(p), ec);
}
inline fs::file_status status(const fs::path& p) {
    VirtualFiles::Stat st;
    if (detail::virtual_stat(p, st)) return detail::virtual_status(st);
    return fs::status(long_path(p));
}
inline fs::file_status status(const fs::path& p, std::error_code& ec) {
    VirtualFiles::Stat st;
    if (detail::virtual_stat(p, st)) {
        if (st.exists) ec.clear(); else ec = std::make_error_code(std::errc::no_such_file_or_directory);
        return detail::virtual_status(st);
    }
    return fs::status(long_path(p), ec);
}
inline std::uintmax_t file_size(const fs::path& p) {
    VirtualFiles::Stat st;
    if (detail::virtual_stat(p, st)) {
        if (!st.exists) detail::virtual_fail("file_size", p, std::errc::no_such_file_or_directory);
        if (st.directory) detail::virtual_fail("file_size", p, std::errc::is_a_directory);
        return st.size;
    }
    return fs::file_size(long_path(p));
}
inline std::uintmax_t file_size(const fs::path& p, std::error_code& ec) {
    VirtualFiles::Stat st;
    if (detail::virtual_stat(p, st)) {
        if (!st.exists || st.directory) {
            ec = std::make_error_code(st.exists ? std::errc::is_a_directory : std::errc::no_such_file_or_directory);
            return static_cast<std::uintmax_t>(-1);
        }
        ec.clear();
        return st.size;
    }
    return fs::file_size(long_path(p), ec);
}
inline fs::file_time_type last_write_time(const fs::path& p) {
    VirtualFiles::Stat st;
    if (detail::virtual_stat(p, st)) {
        if (!st.exists) detail::virtual_fail("last_write_time", p, std::errc::no_such_file_or_directory);
        return st.time;
    }
    return fs::last_write_time(long_path(p));
}
inline fs::file_time_type last_write_time(const fs::path& p, std::error_code& ec) {
    VirtualFiles::Stat st;
    if (detail::virtual_stat(p, st)) {
        if (!st.exists) { ec = std::make_error_code(std::errc::no_such_file_or_directory); return fs::file_time_type::min(); }
        ec.clear();
        return st.time;
    }
    return fs::last_write_time(long_path(p), ec);
}
inline void last_write_time(const fs::path& p, fs::file_time_type t) {
    if (detail::is_virtual(p)) detail::virtual_fail("last_write_time", p, std::errc::read_only_file_system);
    fs::last_write_time(long_path(p), t);
}
inline void last_write_time(const fs::path& p, fs::file_time_type t, std::error_code& ec) {
    if (detail::is_virtual(p)) { ec = std::make_error_code(std::errc::read_only_file_system); return; }
    fs::last_write_time(long_path(p), t, ec);
}
inline bool create_directory(const fs::path& p) {
    if (detail::is_virtual(p)) detail::virtual_fail("create_directory", p, std::errc::read_only_file_system);
    return fs::create_directory(long_path(p));
}
inline bool create_directory(const fs::path& p, std::error_code& ec) {
    if (detail::is_virtual(p)) { ec = std::make_error_code(std::errc::read_only_file_system); return false; }
    return fs::create_directory(long_path(p), ec);
}
inline bool create_directories(const fs::path& p) {
    if (detail::is_virtual(p)) detail::virtual_fail("create_directories", p, std::errc::read_only_file_system);
    return fs::create_directories(long_path(p));
}
inline bool create_directories(const fs::path& p, std::error_code& ec) {
    if (detail::is_virtual(p)) { ec = std::make_error_code(std::errc::read_only_file_system); return false; }
    return fs::create_directories(long_path(p), ec);
}
inline bool remove(const fs::path& p) {
    if (detail::is_virtual(p)) detail::virtual_fail("remove", p, std::errc::read_only_file_system);
    return fs::remove(long_path(p));
}
inline bool remove(const fs::path& p, std::error_code& ec) {
    if (detail::is_virtual(p)) { ec = std::make_error_code(std::errc::read_only_file_system); return false; }
    return fs::remove(long_path(p), ec);
}
inline std::uintmax_t remove_all(const fs::path& p) {
    if (detail::is_virtual(p)) detail::virtual_fail("remove_all", p, std::errc::read_only_file_system);
    return fs::remove_all(long_path(p));
}
inline std::uintmax_t remove_all(const fs::path& p, std::error_code& ec) {
    if (detail::is_virtual(p)) { ec = std::make_error_code(std::errc::read_only_file_system); return static_cast<std::uintmax_t>(-1); }
    return fs::remove_all(long_path(p), ec);
}
inline void rename(const fs::path& from, const fs::path& to) {
    if (detail::is_virtual(from) || detail::is_virtual(to)) detail::virtual_fail("rename", from, std::errc::read_only_file_system);
    fs::rename(long_path(from), long_path(to));
}
inline void rename(const fs::path& from, const fs::path& to, std::error_code& ec) {
    if (detail::is_virtual(from) || detail::is_virtual(to)) { ec = std::make_error_code(std::errc::read_only_file_system); return; }
    fs::rename(long_path(from), long_path(to), ec);
}
namespace detail {
// copy_file out of a mounted container into a real file.
inline bool virtual_copy_out(const fs::path& from, const fs::path& to, fs::copy_options options, std::error_code& ec) {
    std::unique_ptr<std::streambuf> buf;
    if (!virtual_open(from, buf) || !buf) { ec = std::make_error_code(std::errc::no_such_file_or_directory); return false; }
    if (is_virtual(to)) { ec = std::make_error_code(std::errc::read_only_file_system); return false; }
    const bool skip = (options & fs::copy_options::skip_existing) != fs::copy_options::none;
    const bool overwrite = (options & fs::copy_options::overwrite_existing) != fs::copy_options::none;
    if (fs::exists(long_path(to), ec) && !ec) {
        if (skip) return false;
        if (!overwrite) { ec = std::make_error_code(std::errc::file_exists); return false; }
    }
    std::ofstream out(long_path(to), std::ios::binary | std::ios::trunc);
    if (!out) { ec = std::make_error_code(std::errc::permission_denied); return false; }
    out << buf.get();
    if (!out) { ec = std::make_error_code(std::errc::io_error); return false; }
    ec.clear();
    return true;
}
} // namespace detail
inline bool copy_file(const fs::path& from, const fs::path& to, fs::copy_options options, std::error_code& ec) {
    if (detail::is_virtual(from) || detail::is_virtual(to)) return detail::virtual_copy_out(from, to, options, ec);
    return fs::copy_file(long_path(from), long_path(to), options, ec);
}
inline bool copy_file(const fs::path& from, const fs::path& to, fs::copy_options options) {
    if (detail::is_virtual(from) || detail::is_virtual(to)) {
        std::error_code ec;
        const bool done = detail::virtual_copy_out(from, to, options, ec);
        if (ec) throw fs::filesystem_error("copy_file", from, to, ec);
        return done;
    }
    return fs::copy_file(long_path(from), long_path(to), options);
}
inline bool copy_file(const fs::path& from, const fs::path& to) { return skate3::io::copy_file(from, to, fs::copy_options::none); }
inline bool copy_file(const fs::path& from, const fs::path& to, std::error_code& ec) { return skate3::io::copy_file(from, to, fs::copy_options::none, ec); }
inline bool equivalent(const fs::path& a, const fs::path& b, std::error_code& ec) {
    if (detail::is_virtual(a) || detail::is_virtual(b)) {
        ec.clear();
        const std::wstring x = long_path(a).lexically_normal().native(), y = long_path(b).lexically_normal().native();
        return x.size() == y.size() && std::equal(x.begin(), x.end(), y.begin(), [](wchar_t c, wchar_t d) { return std::towlower(c) == std::towlower(d); });
    }
    return fs::equivalent(long_path(a), long_path(b), ec);
}
inline bool equivalent(const fs::path& a, const fs::path& b) {
    if (detail::is_virtual(a) || detail::is_virtual(b)) { std::error_code ec; return skate3::io::equivalent(a, b, ec); }
    return fs::equivalent(long_path(a), long_path(b));
}

// One listed entry: a real one (as std::filesystem lists it) or one inside a mounted container. A mounted container file
// itself lists as a folder. The cached facts are those at listing time, like std::filesystem::directory_entry.
class directory_entry {
public:
    directory_entry() = default;
    explicit directory_entry(const fs::path& p) : path_(p) { refresh(); }
    directory_entry(fs::path p, fs::file_type type, std::uintmax_t size, fs::file_time_type time, bool symlink = false)
        : path_(std::move(p)), type_(type), size_(size), time_(time), symlink_(symlink) {}

    const fs::path& path() const noexcept { return path_; }
    operator const fs::path&() const noexcept { return path_; }
    bool exists() const noexcept { return type_ != fs::file_type::not_found && type_ != fs::file_type::none; }
    bool exists(std::error_code& ec) const noexcept { ec.clear(); return exists(); }
    bool is_regular_file() const noexcept { return type_ == fs::file_type::regular; }
    bool is_regular_file(std::error_code& ec) const noexcept { ec.clear(); return is_regular_file(); }
    bool is_directory() const noexcept { return type_ == fs::file_type::directory; }
    bool is_directory(std::error_code& ec) const noexcept { ec.clear(); return is_directory(); }
    bool is_symlink() const noexcept { return symlink_; }
    bool is_symlink(std::error_code& ec) const noexcept { ec.clear(); return symlink_; }
    bool is_other() const noexcept { return exists() && !is_regular_file() && !is_directory() && !symlink_; }
    std::uintmax_t file_size() const { return skate3::io::file_size(path_); }
    std::uintmax_t file_size(std::error_code& ec) const { return skate3::io::file_size(path_, ec); }
    fs::file_time_type last_write_time() const { return time_; }
    fs::file_time_type last_write_time(std::error_code& ec) const noexcept { ec.clear(); return time_; }
    fs::file_status status() const { return fs::file_status(type_); }
    fs::file_status status(std::error_code& ec) const noexcept { ec.clear(); return fs::file_status(type_); }
    fs::file_status symlink_status() const { return fs::file_status(symlink_ ? fs::file_type::symlink : type_); }
    void refresh() {
        std::error_code ec;
        refresh(ec);
    }
    void refresh(std::error_code& ec) {
        const fs::file_status s = skate3::io::status(path_, ec);
        type_ = s.type();
        size_ = 0;
        if (type_ == fs::file_type::regular) size_ = skate3::io::file_size(path_, ec);
        time_ = skate3::io::last_write_time(path_, ec);
        if (type_ != fs::file_type::not_found) ec.clear();
    }
    bool operator==(const directory_entry& other) const noexcept { return path_ == other.path_; }
    auto operator<=>(const directory_entry& other) const noexcept { return path_ <=> other.path_; }

private:
    fs::path path_;
    fs::file_type type_ = fs::file_type::none;
    std::uintmax_t size_ = 0;
    fs::file_time_type time_{};
    bool symlink_ = false;
};

namespace detail {
// The entries of `dir` (long_path() form paths, like std's listing of a long_path()), sorted as the file system or the
// container gave them. False with ec set when `dir` cannot be listed.
inline bool list_directory(const fs::path& dir, fs::directory_options options, std::vector<directory_entry>& out, std::error_code& ec) {
    out.clear();
    const fs::path root = long_path(dir);
    if (const VirtualFiles* layer = virtual_files()) {
        std::vector<VirtualEntry> entries;
        bool found = false;
        if (layer->list(root, entries, found)) {
            if (!found) { ec = std::make_error_code(std::errc::no_such_file_or_directory); return false; }
            VirtualFiles::Stat self;
            layer->stat(root, self);
            for (const VirtualEntry& e : entries)
                out.emplace_back(root / e.name, e.directory ? fs::file_type::directory : fs::file_type::regular, e.size, self.time);
            ec.clear();
            return true;
        }
    }
    fs::directory_iterator it(root, options, ec);
    if (ec) return false;
    for (const fs::directory_iterator end; it != end; it.increment(ec)) {
        if (ec) { out.clear(); return false; }
        const fs::directory_entry& e = *it;
        std::error_code entry_ec;
        fs::file_type type = e.status(entry_ec).type();
        const bool symlink = e.is_symlink(entry_ec);
        std::uintmax_t size = 0;
        if (type == fs::file_type::regular) {
            VirtualFiles::Stat st;
            if (virtual_stat(e.path(), st) && st.exists && st.directory) type = fs::file_type::directory; // a mounted container
            else size = e.file_size(entry_ec);
        }
        out.emplace_back(e.path(), type, size, e.last_write_time(entry_ec), symlink);
    }
    return !ec;
}
} // namespace detail

// Directory listings. The entries carry the "\\?\" form of the listed folder (so they open, list and stat at any
// depth); use plain_path(entry.path()) where the plain form matters. A listing is read whole when the iterator is made.
class directory_iterator {
public:
    using iterator_category = std::input_iterator_tag;
    using value_type = directory_entry;
    using difference_type = std::ptrdiff_t;
    using pointer = const directory_entry*;
    using reference = const directory_entry&;

    directory_iterator() noexcept = default;
    explicit directory_iterator(const fs::path& p) : directory_iterator(p, fs::directory_options::none) {}
    directory_iterator(const fs::path& p, fs::directory_options options) {
        std::error_code ec;
        start(p, options, ec);
        if (ec) throw fs::filesystem_error("directory_iterator", p, ec);
    }
    directory_iterator(const fs::path& p, std::error_code& ec) { start(p, fs::directory_options::none, ec); }
    directory_iterator(const fs::path& p, fs::directory_options options, std::error_code& ec) { start(p, options, ec); }

    reference operator*() const { return state_->entries[state_->index]; }
    pointer operator->() const { return &state_->entries[state_->index]; }
    directory_iterator& operator++() { advance(); return *this; }
    directory_iterator& increment(std::error_code& ec) { ec.clear(); advance(); return *this; }
    bool operator==(const directory_iterator& other) const noexcept { return state_ == other.state_; }

    friend directory_iterator begin(directory_iterator it) noexcept { return it; }
    friend directory_iterator end(const directory_iterator&) noexcept { return {}; }

private:
    struct State {
        std::vector<directory_entry> entries;
        std::size_t index = 0;
    };
    void start(const fs::path& p, fs::directory_options options, std::error_code& ec) {
        auto state = std::make_shared<State>();
        if (!detail::list_directory(p, options, state->entries, ec)) return;
        if (!state->entries.empty()) state_ = std::move(state);
    }
    void advance() {
        if (state_ && ++state_->index >= state_->entries.size()) state_.reset();
    }
    std::shared_ptr<State> state_;
};

class recursive_directory_iterator {
public:
    using iterator_category = std::input_iterator_tag;
    using value_type = directory_entry;
    using difference_type = std::ptrdiff_t;
    using pointer = const directory_entry*;
    using reference = const directory_entry&;

    recursive_directory_iterator() noexcept = default;
    explicit recursive_directory_iterator(const fs::path& p) : recursive_directory_iterator(p, fs::directory_options::none) {}
    recursive_directory_iterator(const fs::path& p, fs::directory_options options) {
        std::error_code ec;
        start(p, options, ec);
        if (ec) throw fs::filesystem_error("recursive_directory_iterator", p, ec);
    }
    recursive_directory_iterator(const fs::path& p, std::error_code& ec) { start(p, fs::directory_options::none, ec); }
    recursive_directory_iterator(const fs::path& p, fs::directory_options options, std::error_code& ec) { start(p, options, ec); }

    reference operator*() const { return top().entries[top().index]; }
    pointer operator->() const { return &top().entries[top().index]; }
    recursive_directory_iterator& operator++() {
        std::error_code ec;
        increment(ec);
        if (ec) throw fs::filesystem_error("recursive_directory_iterator", ec);
        return *this;
    }
    recursive_directory_iterator& increment(std::error_code& ec) {
        ec.clear();
        if (!state_) return *this;
        const directory_entry& current = **this;
        const bool follow = (state_->options & fs::directory_options::follow_directory_symlink) != fs::directory_options::none;
        if (state_->pending && current.is_directory() && (follow || !current.is_symlink())) {
            Level level;
            std::error_code list_ec;
            if (detail::list_directory(current.path(), state_->options, level.entries, list_ec)) {
                if (!level.entries.empty()) {
                    state_->levels.push_back(std::move(level));
                    state_->pending = true;
                    return *this;
                }
            } else if ((state_->options & fs::directory_options::skip_permission_denied) == fs::directory_options::none ||
                       list_ec != std::errc::permission_denied) {
                ec = list_ec;
                state_.reset();
                return *this;
            }
        }
        state_->pending = true;
        step();
        return *this;
    }
    int depth() const noexcept { return state_ ? static_cast<int>(state_->levels.size()) - 1 : 0; }
    fs::directory_options options() const noexcept { return state_ ? state_->options : fs::directory_options::none; }
    bool recursion_pending() const noexcept { return state_ && state_->pending; }
    void disable_recursion_pending() noexcept { if (state_) state_->pending = false; }
    void pop() {
        if (!state_) return;
        state_->levels.pop_back();
        state_->pending = true;
        step();
    }
    void pop(std::error_code& ec) { ec.clear(); pop(); }
    bool operator==(const recursive_directory_iterator& other) const noexcept { return state_ == other.state_; }

    friend recursive_directory_iterator begin(recursive_directory_iterator it) noexcept { return it; }
    friend recursive_directory_iterator end(const recursive_directory_iterator&) noexcept { return {}; }

private:
    struct Level {
        std::vector<directory_entry> entries;
        std::size_t index = 0;
    };
    struct State {
        std::vector<Level> levels;
        fs::directory_options options = fs::directory_options::none;
        bool pending = true;
    };
    const Level& top() const { return state_->levels.back(); }
    void start(const fs::path& p, fs::directory_options options, std::error_code& ec) {
        auto state = std::make_shared<State>();
        state->options = options;
        Level level;
        if (!detail::list_directory(p, options, level.entries, ec)) return;
        if (level.entries.empty()) return;
        state->levels.push_back(std::move(level));
        state_ = std::move(state);
    }
    // Moves to the next entry, climbing out of finished folders; the end when the top folder is done.
    void step() {
        while (state_) {
            if (state_->levels.empty()) { state_.reset(); return; }
            Level& level = state_->levels.back();
            if (++level.index < level.entries.size()) return;
            state_->levels.pop_back();
            if (state_->levels.empty()) { state_.reset(); return; }
            // the parent's index still points at the folder just finished: step past it on the next loop
        }
    }
    std::shared_ptr<State> state_;
};

// The rest of a stream's bytes in 64 KB reads: the same bytes as std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), {}),
// without a function call per byte (research/PERFORMANCE.md).
inline std::vector<std::uint8_t> read_rest(std::istream& in) {
    std::vector<std::uint8_t> bytes;
    std::vector<char> chunk(1 << 16);
    while (in.read(chunk.data(), static_cast<std::streamsize>(chunk.size())) || in.gcount() > 0)
        bytes.insert(bytes.end(), chunk.data(), chunk.data() + in.gcount());
    return bytes;
}

} // namespace skate3::io
