// ==== iso playtest ==== ctest playtest_layout: the pack on the end of skate 3.exe (playtest_layout.hpp) is read and unpacked
// into gamedata\cache\files, only what changed is rewritten, files an earlier pack had are removed, files the game wrote are
// kept. `playtest_layout_tests --where` prints what detect() sees for this exe (a diagnostic, run from a playtest folder).
#include "playtest_layout.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace pl = playtest_layout;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "PASS " : "FAIL ") << what << "\n";
    if (!ok) ++failures;
}
std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
void write(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary | std::ios::trunc) << s;
}
// An "exe" with files packed onto it the way tools/make_playtest.py does.
void make_exe(const fs::path& exe, const std::vector<std::pair<std::string, std::string>>& files, const std::string& build, const std::string& id) {
    std::string bytes = "MZ fake program";
    std::string index = "S3PACK 1 " + build + " " + id + "\n";
    for (const auto& [path, content] : files) {
        index += std::to_string(bytes.size()) + " " + std::to_string(content.size()) + " " + std::to_string(std::hash<std::string>{}(content)) + " " + path + "\n";
        bytes += content;
    }
    const std::uint64_t index_offset = bytes.size(), index_size = index.size(), zero = 0;
    bytes += index;
    bytes += "S3PLYPK1";
    bytes.append(reinterpret_cast<const char*>(&index_offset), 8);
    bytes.append(reinterpret_cast<const char*>(&index_size), 8);
    bytes.append(reinterpret_cast<const char*>(&zero), 8);
    write(exe, bytes);
}
// ==== smaller exe ==== an S3PACK 2 exe: each file {path, stored bytes, file size} (stored != size = a zlib stream).
struct Stored { std::string path, stored; std::size_t size; };
void make_exe_v2(const fs::path& exe, const std::vector<Stored>& files, const std::string& build, const std::string& id) {
    std::string bytes = "MZ fake program";
    std::string index = "S3PACK 2 " + build + " " + id + "\n";
    for (const auto& f : files) {
        index += std::to_string(bytes.size()) + " " + std::to_string(f.stored.size()) + " " + std::to_string(f.size) + " " +
                 std::to_string(std::hash<std::string>{}(f.stored)) + " " + f.path + "\n";
        bytes += f.stored;
    }
    const std::uint64_t index_offset = bytes.size(), index_size = index.size(), zero = 0;
    bytes += index;
    bytes += "S3PLYPK1";
    bytes.append(reinterpret_cast<const char*>(&index_offset), 8);
    bytes.append(reinterpret_cast<const char*>(&index_size), 8);
    bytes.append(reinterpret_cast<const char*>(&zero), 8);
    write(exe, bytes);
}
// zlib.compress(b"compressed " * 20, 9) (Python): 22 bytes for 220.
const std::string deflated_sample("\x78\xda\x4b\xce\xcf\x2d\x28\x4a\x2d\x2e\x4e\x4d\x51\x48\x1e\x6e\x4c\x00\x87\xc1\x56\xa5", 22);
} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "--where") {
        std::cout << "exe " << pl::executable_path().string() << "\n";
        const auto layout = pl::detect(1, argv);
        std::cout << "detect: " << (layout ? "playtest, gamedata " + layout->gamedata.string() : std::string("not a playtest start")) << "\n";
        if (layout) std::cout << "iso: " << pl::find_iso(layout->gamedata).string() << "\n";
        if (layout) { // ==== xex reader ==== the title update the start would take from gamedata\ (DLC\ is checked by the start)
            std::vector<std::string> notes;
            std::error_code ec;
            fs::path tu;
            for (skate3::io::directory_iterator it(layout->gamedata, ec), end; !ec && it != end && tu.empty(); it.increment(ec))
                if (it->is_regular_file()) tu = pl::title_update_xexp(skate3::io::plain_path(it->path()), notes);
            std::cout << "title update: " << (tu.empty() ? std::string("none in gamedata\\") : tu.string()) << "\n";
        }
        const auto pack = pl::read_pack(pl::executable_path());
        std::cout << "pack: " << (pack ? std::to_string(pack->files.size()) + " files, build " + pack->build_id : std::string("none")) << "\n";
        return 0;
    }
    const fs::path tmp = fs::temp_directory_path() / ("skate3-playtest-layout-tests-" + std::to_string(std::random_device{}()));
    try {
        pl::Layout l;
        l.exe = tmp / "skate 3.exe";
        l.gamedata = tmp / "gamedata";
        l.cache = l.gamedata / "cache";
        l.files = l.cache / "files";
        check(!pl::read_pack(tmp / "missing.exe"), "no pack on a missing exe");
        write(tmp / "plain.exe", "MZ just a program");
        check(!pl::read_pack(tmp / "plain.exe"), "no pack on a plain exe");

        make_exe(l.exe, {{"private/a.txt", "alpha"}, {"private/sub/b.bin", std::string("b\0b", 3)}, {"work/c.txt", "gamma"}}, "123456", "p1");
        l.pack = pl::read_pack(l.exe);
        check(l.pack && l.pack->files.size() == 3 && l.pack->build_id == "123456" && l.pack->pack_id == "p1", "read the pack index");
        check(pl::sync_pack(l) == 3, "first start unpacks every file");
        check(read(l.files / "private/a.txt") == "alpha" && read(l.files / "private/sub/b.bin") == std::string("b\0b", 3) &&
                  read(l.files / "work/c.txt") == "gamma", "unpacked bytes");
        check(pl::sync_pack(l) == 0, "a second start with the same pack writes nothing");
        write(l.files / "private/cas/custom.s3skater", "the player's skater");

        make_exe(l.exe, {{"private/a.txt", "alpha"}, {"work/c.txt", "gamma 2"}, {"private/d.txt", "delta"}}, "654321", "p2");
        l.pack = pl::read_pack(l.exe);
        check(pl::sync_pack(l) == 2, "a new build rewrites only the changed and new files");
        check(read(l.files / "work/c.txt") == "gamma 2" && read(l.files / "private/d.txt") == "delta", "changed and new files");
        check(!fs::exists(l.files / "private/sub/b.bin"), "a file the new pack no longer has is removed");
        check(read(l.files / "private/cas/custom.s3skater") == "the player's skater", "a file the game wrote itself is kept");

        // ==== smaller exe ==== S3PACK 2: a raw file and a deflated one unpack to their bytes; a damaged stream is refused.
        {
            std::string expected;
            for (int i = 0; i < 20; ++i) expected += "compressed ";
            pl::Layout v2 = l;
            v2.exe = tmp / "v2" / "skate 3.exe";
            v2.gamedata = tmp / "v2" / "gamedata";
            v2.cache = v2.gamedata / "cache";
            v2.files = v2.cache / "files";
            std::vector<Stored> files{{"private/raw.txt", "raw bytes", 9}, {"work/deep/packed.txt", deflated_sample, expected.size()}};
            for (int i = 0; i < 40; ++i) files.push_back({"private/many/" + std::to_string(i) + ".txt", deflated_sample, expected.size()});
            make_exe_v2(v2.exe, files, "222222", "v2a");
            v2.pack = pl::read_pack(v2.exe);
            check(v2.pack && v2.pack->files.size() == 42 && v2.pack->files[1].stored == 22 && v2.pack->files[1].size == 220,
                  "S3PACK 2: stored and file sizes read");
            check(pl::sync_pack(v2) == 42, "S3PACK 2: every file unpacked (on several threads)");
            bool same = read(v2.files / "private/raw.txt") == "raw bytes" && read(v2.files / "work/deep/packed.txt") == expected;
            for (int i = 0; i < 40; ++i) same = same && read(v2.files / ("private/many/" + std::to_string(i) + ".txt")) == expected;
            check(same, "S3PACK 2: a raw file as is, deflated files inflated");
            check(pl::sync_pack(v2) == 0, "S3PACK 2: a second start writes nothing");
            std::string damaged = deflated_sample;
            damaged[10] = static_cast<char>(damaged[10] ^ 0x55);
            make_exe_v2(v2.exe, {{"private/bad.txt", damaged, expected.size()}}, "333333", "v2b");
            v2.pack = pl::read_pack(v2.exe);
            bool refused_damaged = false;
            try { pl::sync_pack(v2); } catch (const std::exception&) { refused_damaged = true; }
            check(refused_damaged && !fs::exists(v2.files / "private/bad.txt"), "S3PACK 2: a damaged deflated file is refused, not written");
        }

        make_exe(tmp / "evil.exe", {{"../escape.txt", "no"}}, "1", "x");
        bool refused = false;
        try { pl::read_pack(tmp / "evil.exe"); } catch (const std::exception&) { refused = true; }
        check(refused, "a pack path that leaves the folder is refused");

        // ==== xex reader ==== the title update next to the ISO: a bare default.xexp (any case) is taken, other files are not.
        // Only Title Update 3: the delta patch header's target version (xex::kSkate3Tu3); another Skate 3 update maps another
        // executable ("Stats: truncated TU3 image", 2026-12-08). A header-only XEX2 delta patch: flags, data offset, security
        // info offset, one optional header (0x5FF, the delta descriptor: target version at +4, source at +8).
        const auto patch_header = [](std::uint32_t source, std::uint32_t target) {
            std::string h(0x300, '\0');
            const auto put = [&](std::size_t at, std::uint32_t v) {
                for (int i = 0; i < 4; ++i) h[at + i] = static_cast<char>(v >> (24 - 8 * i));
            };
            h.replace(0, 4, "XEX2");
            put(0x4, 0x40);    // delta patch
            put(0x8, 0x300);   // data offset: the header is all of it
            put(0x10, 0x100);  // security info (0x184 bytes)
            put(0x14, 1);      // one optional header
            put(0x18, 0x5FF);  // the delta patch descriptor ...
            put(0x1C, 0x30);   // ... at 0x30 (0x58 bytes)
            put(0x30 + 0x4, target);
            put(0x30 + 0x8, source);
            return h;
        };
        std::vector<std::string> notes;
        write(tmp / "tu" / "Default.XEXP", patch_header(0x00000003, 0x00000303));
        write(tmp / "tu2" / "default.xexp", patch_header(0x00000003, 0x00000203));
        write(tmp / "tu" / "readme.txt", "not a title update");
        write(tmp / "junk" / "default.xexp", "XEX? a patch");
        check(pl::title_update_xexp(tmp / "tu" / "Default.XEXP", notes) == tmp / "tu" / "Default.XEXP" && notes.size() == 1,
              "a bare TU3 default.xexp is the title update");
        check(pl::title_update_xexp(tmp / "tu" / "readme.txt", notes).empty() && notes.size() == 1, "another file is not");
        const fs::path abroad(u8"\u043b\u0438\u043d\u0438\u044f \u30ad\u30c3\u30af \u0e01.\u043b\u30ad\u0e01"); // a name no code page holds
        write(tmp / "tu" / abroad, "a readme");
        check(pl::title_update_xexp(tmp / "tu" / abroad, notes).empty() && notes.size() == 1 && pl::find_iso(tmp / "tu").empty(),
              "nor is one named in other alphabets, without an error");
        pl::Layout elsewhere;
        elsewhere.gamedata = tmp / abroad / "gamedata";
        std::string why;
        try { pl::prepare(elsewhere); } catch (const std::exception& e) { why = e.what(); }
        check(why.find("Move the game to another folder") != std::string::npos, "a game folder named in other alphabets: says to move the game");
        check(pl::title_update_xexp(tmp / "none" / "default.xexp", notes).empty() && notes.size() == 1, "a missing default.xexp is not");
        check(pl::title_update_xexp(tmp / "tu2" / "default.xexp", notes).empty() && notes.size() == 2 &&
                  pl::tu3_skip_reason(notes.back()) == "it makes game version 0.0.2.3, Title Update 3 makes 0.0.3.3",
              "another title update is not, and the note says which version it makes");
        check(pl::title_update_xexp(tmp / "junk" / "default.xexp", notes).empty() && notes.size() == 3 &&
                  pl::tu3_skip_reason(notes.back()) == "not an XEX2 delta patch",
              "a default.xexp that is not a delta patch is not");
        check(skate3::xex::version_string(0x20445100u) == "2.0.17489.0", "xex2 version words are 4.4.16.8 bits");
        // Your own TU3 package (dev setup's "Title Update" folder), read through the mounted package like a playtest start.
        if (const auto files = skate3::game_files::root()) {
            const auto package = *files / "Title Update" / "TU_12K2276_000000C000000.00000000000O3";
            if (fs::is_regular_file(package)) {
                std::vector<std::string> own;
                check(pl::title_update_xexp(package, own) == package / "default.xexp" && own.size() == 1 &&
                          pl::tu3_skip_reason(own.back()).empty(),
                      "your TU3 package is the title update");
            } else std::cout << "SKIP your TU3 package: none at " << package.string() << "\n";
        }
    } catch (const std::exception& e) {
        check(false, std::string("exception: ") + e.what());
    }
    std::error_code ec;
    fs::remove_all(tmp, ec);
    std::cout << failures << " failure(s)\n";
    return failures ? 1 : 0;
}
