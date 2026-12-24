#pragma once
// ==== names from abroad ==== A file name can hold letters this PC's code page lacks (a map, a demo or a font named in another alphabet),
// and std::filesystem::path::string() throws on them. The game's own text is narrow, so one such file in a folder it lists closed the
// game, or kept it from starting. A listing leaves the file out (plain_name) or writes its name with name_text.
#include <exception>
#include <filesystem>
#include <string>

namespace skate3::io {

// Whether this PC can write the path as plain text.
inline bool plain_name(const std::filesystem::path& p) {
    try { (void)p.string(); return true; } catch (const std::exception&) { return false; }
}
// The path as text for a list, a message or a log: as this PC writes it, else its UTF-8 bytes.
inline std::string name_text(const std::filesystem::path& p) {
    if (plain_name(p)) return p.string();
    const auto u = p.u8string();
    return {u.begin(), u.end()};
}

} // namespace skate3::io
