// SPDX-License-Identifier: GPL-3.0-only
// ==== iso playtest ==== ctest game_volume: disc images and STFS packages read in place through skate3::io (game_volume.hpp).
//
// Always: small synthetic images (the same ones tools/setup/test_setup_readers.py builds): a game-only disc image and the
// same image behind an XGD3 offset, a LIVE package with a contiguous file and one chained backwards through its hash table.
// With arguments ISO PREPARED_GAME [DLC_PACKAGES PREPARED_DLC] (the player's own files and SETUP's extraction of them): every
// disc file's size, the bytes of every file under 4 MB and sampled ranges of the rest match the extracted copies; the same for
// the DLC packages; BigArchive opens db.big straight out of the image.
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/game_volume.hpp"
#include "skate3/io/long_path.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace io = skate3::io;
using namespace skate3::assets;

namespace {

int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "PASS " : "FAIL ") << what << "\n";
    if (!ok) ++failures;
}

using Bytes = std::vector<std::uint8_t>;
constexpr std::size_t kSector = 2048;

void put32le(Bytes& b, std::size_t at, std::uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = static_cast<std::uint8_t>(v >> (8 * i)); }
void put32be(Bytes& b, std::size_t at, std::uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = static_cast<std::uint8_t>(v >> (24 - 8 * i)); }
void put24le(Bytes& b, std::size_t at, std::uint32_t v) { for (int i = 0; i < 3; ++i) b[at + i] = static_cast<std::uint8_t>(v >> (8 * i)); }

Bytes dir_entry(std::uint16_t left, std::uint16_t right, std::uint32_t sector, std::uint32_t size, std::uint8_t attrs, const std::string& name) {
    Bytes e(14 + name.size());
    e[0] = static_cast<std::uint8_t>(left); e[1] = static_cast<std::uint8_t>(left >> 8);
    e[2] = static_cast<std::uint8_t>(right); e[3] = static_cast<std::uint8_t>(right >> 8);
    put32le(e, 4, sector);
    put32le(e, 8, size);
    e[12] = attrs;
    e[13] = static_cast<std::uint8_t>(name.size());
    std::memcpy(e.data() + 14, name.data(), name.size());
    while (e.size() % 4) e.push_back(0xFF);
    return e;
}

Bytes pattern(std::size_t n, int mul, int add = 0) {
    Bytes out(n);
    for (std::size_t i = 0; i < n; ++i) out[i] = static_cast<std::uint8_t>((i * mul + add) & 255);
    return out;
}

Bytes make_xiso(std::size_t offset, const Bytes& xex, const Bytes& db) {
    Bytes img(offset + 44 * kSector, 0); // db.big (sector 38) runs into sector 40
    auto put = [&](std::size_t sector, const Bytes& data) { std::copy(data.begin(), data.end(), img.begin() + static_cast<std::ptrdiff_t>(offset + sector * kSector)); };
    auto pad = [](Bytes b) { b.resize(kSector, 0xFF); return b; };
    // root (sector 33): "data" (folder) with right child "default.xex"
    const Bytes e0 = dir_entry(0, 0, 34, kSector, 0x10, "data");
    Bytes root = dir_entry(0, static_cast<std::uint16_t>(e0.size() / 4), 34, kSector, 0x10, "data");
    const Bytes e1 = dir_entry(0, 0, 37, static_cast<std::uint32_t>(xex.size()), 0x20, "default.xex");
    root.insert(root.end(), e1.begin(), e1.end());
    put(33, pad(root));
    put(34, pad(dir_entry(0, 0, 35, kSector, 0x10, "big")));
    put(35, pad(dir_entry(0, 0, 38, static_cast<std::uint32_t>(db.size()), 0x20, "db.big")));
    put(37, xex);
    put(38, db);
    Bytes vd(kSector, 0);
    std::memcpy(vd.data(), "MICROSOFT*XBOX*MEDIA", 20);
    put32le(vd, 20, 33);
    put32le(vd, 24, kSector);
    std::memcpy(vd.data() + 0x7EC, "MICROSOFT*XBOX*MEDIA", 20);
    put(32, vd);
    return img;
}

Bytes make_stfs(const Bytes& a, const Bytes& b) {
    const std::size_t first_table = 0xB000;
    Bytes data(first_table + 8 * 0x1000, 0);
    std::memcpy(data.data(), "LIVE", 4);
    put32be(data, 0x340, 0xAD0E);       // header size -> first table at 0xB000
    put32be(data, 0x344, 0x00000002);   // DLC
    put32be(data, 0x360, 0x454108E6);   // Skate 3
    const std::string name = "Test Pack";
    for (std::size_t i = 0; i < name.size(); ++i) data[0x411 + 2 * i + 1] = static_cast<std::uint8_t>(name[i]);
    data[0x379] = 0x24;
    data[0x37B] = 0x01;                 // one hash-table block
    data[0x37C] = 1;                    // file table: 1 block
    put24le(data, 0x37E, 0);            // at block 0
    put32be(data, 0x395, 5);            // allocated blocks
    auto block = [&](std::size_t n) { return first_table + (1 + n) * 0x1000; };
    auto entry = [&](std::size_t i, const std::string& file, bool contiguous, std::uint32_t blocks, std::uint32_t first, std::uint32_t size) {
        const std::size_t at = block(0) + i * 0x40;
        std::memcpy(data.data() + at, file.data(), file.size());
        data[at + 0x28] = static_cast<std::uint8_t>(file.size() | (contiguous ? 0x40 : 0));
        put24le(data, at + 0x29, blocks);
        put24le(data, at + 0x2C, blocks);
        put24le(data, at + 0x2F, first);
        data[at + 0x32] = 0xFF; data[at + 0x33] = 0xFF; // parent -1
        put32be(data, at + 0x34, size);
    };
    entry(0, "a.big", true, 2, 1, static_cast<std::uint32_t>(a.size()));
    entry(1, "b.big", false, 2, 4, static_cast<std::uint32_t>(b.size()));
    std::copy(a.begin(), a.begin() + 0x1000, data.begin() + static_cast<std::ptrdiff_t>(block(1)));
    std::copy(a.begin() + 0x1000, a.end(), data.begin() + static_cast<std::ptrdiff_t>(block(2)));
    std::copy(b.begin(), b.begin() + 0x1000, data.begin() + static_cast<std::ptrdiff_t>(block(4)));
    std::copy(b.begin() + 0x1000, b.end(), data.begin() + static_cast<std::ptrdiff_t>(block(3)));
    put32be(data, first_table + 4 * 0x18 + 0x14, 0x80000003); // level-0 hash entry 4: next block 3
    return data;
}

void write(const fs::path& p, const Bytes& b) {
    io::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

Bytes read_all(const fs::path& p) {
    io::ifstream in(p, std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

Bytes read_range(const fs::path& p, std::uint64_t at, std::size_t n) {
    io::ifstream in(p, std::ios::binary);
    in.seekg(static_cast<std::streamoff>(at));
    Bytes out(n);
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(n));
    out.resize(static_cast<std::size_t>(in.gcount()));
    return out;
}

void synthetic(const fs::path& tmp) {
    const Bytes xex = [] { Bytes b = {'X', 'E', 'X', '2'}; const Bytes r = pattern(200, 1); b.insert(b.end(), r.begin(), r.end()); return b; }();
    const Bytes db = pattern(5000, 7);
    for (const std::size_t offset : {std::size_t(0), std::size_t(0x02080000)}) {
        const std::string tag = offset ? " (XGD3 offset)" : " (game-only image)";
        const fs::path iso = tmp / (offset ? "full disc.iso" : "game.iso");
        write(iso, make_xiso(offset, xex, db));
        check(identify_container(iso) == ContainerKind::disc_image, "identify a disc image" + tag);
        const MountedContainer m = mount_container(iso);
        check(m.kind == ContainerKind::disc_image && m.files == 2 && m.partition == offset, "mount the disc image" + tag);
        check(io::is_directory(iso) && !io::is_regular_file(iso), "a mounted image looks like a folder" + tag);
        check(io::exists(iso / "data" / "big" / "db.big") && io::is_regular_file(iso / "DATA/Big/DB.BIG"), "exists / any case / either separator" + tag);
        check(!io::exists(iso / "data" / "missing.big"), "a missing file inside the image" + tag);
        check(io::file_size(iso / "default.xex") == xex.size(), "file_size" + tag);
        check(read_all(iso / "data/big/db.big") == db, "ifstream reads a file unchanged" + tag);
        check(read_range(iso / "data/big/db.big", 4321, 300) == Bytes(db.begin() + 4321, db.begin() + 4621), "seekg + read a range" + tag);
        std::vector<std::string> names;
        for (const auto& e : io::directory_iterator(iso)) names.push_back(e.path().filename().string() + (e.is_directory() ? "/" : ""));
        check(names == std::vector<std::string>{"data/", "default.xex"}, "directory_iterator lists the image's root" + tag);
        std::size_t files = 0;
        for (io::recursive_directory_iterator it(iso), end; it != end; ++it) files += it->is_regular_file() ? 1 : 0;
        check(files == 2, "recursive_directory_iterator walks the image" + tag);
        io::ofstream write_in(iso / "data" / "new.bin");
        check(!write_in, "writing inside the image fails" + tag);
        std::error_code ec;
        check(!io::remove(iso / "default.xex", ec) && ec, "remove inside the image fails" + tag);
        check(io::copy_file(iso / "default.xex", tmp / "copied.xex", fs::copy_options::overwrite_existing) && read_all(tmp / "copied.xex") == xex,
              "copy_file out of the image" + tag);
    }
    const Bytes a = pattern(6000, 3), b = pattern(5000, 11, 5);
    const fs::path dlc = tmp / "DLC";
    io::create_directories(dlc);
    const fs::path pack = dlc / "0123456789ABCDEF";
    write(pack, make_stfs(a, b));
    check(identify_container(pack) == ContainerKind::package, "identify an STFS package");
    const MountedContainer m = mount_container(pack);
    check(m.kind == ContainerKind::package && m.title_id == 0x454108E6 && m.content_type == 2 && m.display_name == "Test Pack" && m.files == 2,
          "mount the package (header fields, file table)");
    check(read_all(pack / "a.big") == a, "package: a contiguous file");
    check(read_all(pack / "b.big") == b, "package: a file chained through the hash table");
    check(read_range(pack / "b.big", 4000, 1000) == Bytes(b.begin() + 4000, b.end()), "package: a range across the chained blocks");
    bool listed_as_folder = false;
    for (const auto& e : io::directory_iterator(dlc)) listed_as_folder |= e.path().filename() == pack.filename() && e.is_directory();
    check(listed_as_folder, "a mounted package lists as a folder in its real parent");
    check(mount_container(pack).files == 2 && mounted_containers().size() == 3, "mounting again is a no-op");
}

// The player's own files against SETUP's extraction.
void real(const fs::path& iso, const fs::path& prepared_game, const fs::path& dlc_packages, const fs::path& prepared_dlc) {
    const MountedContainer m = mount_container(iso);
    std::cout << "disc image: " << m.files << " files, " << m.bytes / 1000000 << " MB, partition " << m.partition << "\n";
    std::size_t compared = 0, size_mismatch = 0, byte_mismatch = 0;
    std::mt19937_64 random(42);
    for (const std::string& rel : container_files(iso)) {
        const fs::path extracted = prepared_game / rel;
        if (!io::exists(extracted)) continue; // SETUP keeps only the game's files (not $SystemUpdate)
        const std::uint64_t size = io::file_size(iso / rel);
        if (size != io::file_size(extracted)) { ++size_mismatch; std::cout << "  size differs: " << rel << "\n"; continue; }
        ++compared;
        if (size < (4u << 20)) {
            if (read_all(iso / rel) != read_all(extracted)) { ++byte_mismatch; std::cout << "  bytes differ: " << rel << "\n"; }
            continue;
        }
        for (int i = 0; i < 4; ++i) {
            const std::uint64_t at = i == 0 ? 0 : i == 3 ? size - std::min<std::uint64_t>(size, 70000) : random() % (size - 70000);
            if (read_range(iso / rel, at, 70000) != read_range(extracted, at, 70000)) { ++byte_mismatch; std::cout << "  range differs: " << rel << "\n"; break; }
        }
    }
    check(compared > 50 && size_mismatch == 0 && byte_mismatch == 0,
          "disc image matches SETUP's extraction (" + std::to_string(compared) + " files compared)");
    const BigArchive db(iso / "data" / "big" / "db.big");
    const BigArchive db_extracted(prepared_game / "data" / "big" / "db.big");
    bool same = db.entries().size() == db_extracted.entries().size() && !db.entries().empty();
    for (std::size_t i = 0; same && i < db.entries().size(); i += std::max<std::size_t>(1, db.entries().size() / 25))
        same = db.entries()[i].path == db_extracted.entries()[i].path && db.read(db.entries()[i]) == db_extracted.read(db_extracted.entries()[i]);
    check(same, "BigArchive reads db.big straight out of the image (" + std::to_string(db.entries().size()) + " entries)");

    if (dlc_packages.empty()) return;
    std::size_t packs = 0, dlc_files = 0, dlc_bad = 0;
    for (const auto& e : io::directory_iterator(dlc_packages)) {
        if (identify_container(e.path()) != ContainerKind::package) continue;
        const MountedContainer pkg = mount_container(e.path());
        ++packs;
        for (const std::string& rel : container_files(e.path())) {
            const fs::path extracted = prepared_dlc / e.path().filename() / rel;
            if (!io::exists(extracted)) continue;
            ++dlc_files;
            const std::uint64_t size = io::file_size(e.path() / rel);
            bool ok = size == io::file_size(extracted);
            for (int i = 0; ok && i < 6; ++i) {
                const std::uint64_t at = size <= 300000 ? 0 : i == 0 ? 0 : i == 5 ? size - 300000 : random() % (size - 300000);
                ok = read_range(e.path() / rel, at, 300000) == read_range(extracted, at, 300000);
            }
            if (!ok) { ++dlc_bad; std::cout << "  differs: " << pkg.display_name << " " << rel << "\n"; }
        }
    }
    check(packs > 0 && dlc_files > 0 && dlc_bad == 0,
          "DLC packages match SETUP's extraction (" + std::to_string(packs) + " packages, " + std::to_string(dlc_files) + " files)");
}

} // namespace

int main(int argc, char** argv) {
    const fs::path tmp = fs::temp_directory_path() / ("skate3-game-volume-tests-" + std::to_string(std::random_device{}()));
    io::create_directories(tmp);
    try {
        synthetic(tmp);
        if (argc >= 3 && io::exists(argv[1]) && io::exists(argv[2]))
            real(argv[1], argv[2], argc >= 5 ? fs::path(argv[3]) : fs::path(), argc >= 5 ? fs::path(argv[4]) : fs::path());
        else
            std::cout << "SKIP the player's own ISO (no ISO / prepared folder given)\n";
    } catch (const std::exception& e) {
        check(false, std::string("exception: ") + e.what());
    }
    std::error_code ec;
    fs::remove_all(tmp, ec);
    std::cout << failures << " failure(s)\n";
    return failures ? 1 : 0;
}
