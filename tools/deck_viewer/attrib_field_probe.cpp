// Read-only diagnostic: prints every db.big collection holding the given 64-bit field keys.
// Usage: skate3_attrib_field_probe <db.big> <hex key>...
#include "skate3/assets/game_data.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/object_dropper.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/rx2_ui_textures.hpp"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    if (std::strcmp(argv[1], "--arena-splines") == 0 && argc > 3) { // --arena-splines missions.big GROUP: each stream asset's RX2 records, EB0021 ids
        for (const char* stream : {"Sim", "Pres", "Tex"}) try {
            skate3::assets::WorldArchive world(skate3::assets::WorldStreamLocation{argv[2], std::string("data/content/missions/") + argv[3]});
            world.for_each_asset(stream, 0, [&](const skate3::assets::StreamAsset& a) {
                std::printf("%s asset %016llX type %08X size %zu cell %s\n", stream, static_cast<unsigned long long>(a.asset_id), a.asset_type, a.data.size(), a.cell.c_str());
                const auto& b = a.data;
                const auto word = [&](std::size_t o) -> std::uint32_t { return o + 4 <= b.size() ? (std::uint32_t{b[o]} << 24 | std::uint32_t{b[o + 1]} << 16 | std::uint32_t{b[o + 2]} << 8 | b[o + 3]) : 0u; };
                if (b.size() < 0x40) return;
                const std::size_t dir = word(0x30), n = word(0x20);
                if (dir > b.size() || n > (b.size() - dir) / 24) { std::printf("   not an RW4 directory\n"); return; }
                for (std::size_t i = 0; i < n; ++i) {
                    const auto rec = dir + i * 24;
                    const auto base = word(rec), size = word(rec + 8), type = word(rec + 20);
                    std::printf("   record %08X base %u size %u\n", type, base, size);
                    if (type != 0x00EB0021 || base + 12 > b.size()) continue;
                    const std::size_t count = word(base), headers = word(base + 8);
                    for (std::size_t j = 0; j < count && base + headers + j * 64 + 64 <= b.size(); ++j) {
                        const auto h = base + headers + j * 64;
                        std::printf("      spline %08X%08X flags %u segments %u\n", word(h + 8), word(h + 12), word(h + 48), word(h + 52));
                    }
                }
            });
        } catch (const std::exception& e) { std::printf("%s: %s\n", stream, e.what()); }
        return 0;
    }
    if (std::strcmp(argv[1], "--rx2tex") == 0 && argc > 5) { // --rx2tex ARCHIVE.big ENTRY NAME OUT.ppm: one named RX2 texture's mip 0 (RGB, then A)
        const skate3::assets::BigArchive archive(argv[2]);
        const auto* entry = archive.find(argv[3]);
        if (!entry) { std::puts("no such entry"); return 1; }
        const auto bytes = archive.read(*entry);
        auto t = skate3::assets::decode_rx2_texture(bytes, argv[4]);
        if (!t) t = skate3::assets::decode_rx2_rgb565_texture(bytes, argv[4]);
        if (!t) { std::puts("no such texture (or format)"); return 1; }
        std::printf("%s %ux%u\n", argv[4], t->width, t->height);
        for (int pass = 0; pass < 2; ++pass) {
            const std::string out = std::string(argv[5]) + (pass ? ".alpha.pgm" : "");
            std::FILE* f = nullptr;
            if (fopen_s(&f, out.c_str(), "wb") != 0 || !f) return 1;
            std::fprintf(f, pass ? "P5\n%u %u\n255\n" : "P6\n%u %u\n255\n", t->width, t->height);
            for (std::size_t i = 0; i < std::size_t(t->width) * t->height; ++i) {
                if (pass) std::fputc(t->rgba[4 * i + 3], f);
                else std::fwrite(&t->rgba[4 * i], 1, 3, f);
            }
            std::fclose(f);
        }
        return 0;
    }
    if (std::strcmp(argv[1], "--dmo") == 0 && argc > 3) { // --dmo PARKASSETS.big NAME: every RX2 dictionary object of one DMO model
        const skate3::assets::BigArchive archive(argv[2]);
        const auto catalog = skate3::assets::load_dropper_catalog(archive);
        const auto* item = skate3::assets::find_dropper_item(catalog, argv[3]);
        if (!item) { std::puts("no such DMO"); return 1; }
        char file[40];
        std::snprintf(file, sizeof file, "0x%016llx.rx2", static_cast<unsigned long long>(item->arena_id));
        const auto bytes = archive.read(*archive.find(file));
        const auto arena = skate3::assets::parse_rx2(bytes, item->name);
        // Optional 5th argument: one more RX2 type (hex) to dump in full, e.g. 00EB001B (the pegasus instance record).
        const std::uint32_t extra = argc > 4 ? static_cast<std::uint32_t>(std::strtoul(argv[4], nullptr, 16)) : 0u;
        for (const auto& d : arena.dictionary) {
            std::printf("type %08X ptr %llu size %u\n", d.type_id, static_cast<unsigned long long>(d.ptr), static_cast<unsigned>(d.size));
            if ((d.type_id >> 16) != 0x0008u && d.type_id != extra) continue;
            for (std::size_t i = 0; i < d.size && i < 512; i += 16) {
                std::printf("   +%03zx:", i);
                for (std::size_t k = i; k < i + 16 && k < d.size; k += 4) {
                    const auto* b = bytes.data() + d.ptr + k;
                    const std::uint32_t u = (std::uint32_t(b[0]) << 24) | (std::uint32_t(b[1]) << 16) | (std::uint32_t(b[2]) << 8) | b[3];
                    float f; std::memcpy(&f, &u, 4);
                    std::printf(" %08X(%g)", u, f);
                }
                std::printf("\n");
            }
        }
        return 0;
    }
    const auto db = skate3::assets::load_attrib_database(argv[1]);
    if (std::strcmp(argv[2], "--classes") == 0) { // every class name
        for (const auto& c : db.classes()) std::printf("%s\n", db.name(c.key).c_str());
        return 0;
    }
    if (std::strcmp(argv[2], "--class") == 0 && argc > 3) { // every collection of a class, every own value
        const auto cls = skate3::assets::attrib_hash64(argv[3]);
        for (const auto& c : db.collections()) {
            if (c.class_key != cls) continue;
            std::printf("coll=%s parent=%s key=%016llX\n", db.name(c.key).c_str(), db.name(c.parent).c_str(), static_cast<unsigned long long>(c.key));
            for (const auto& v : c.values) {
                std::printf("  %s type=%s:", db.name(v.field).c_str(), db.name(v.type).c_str());
                if (v.is_text()) std::printf(" \"%s\"", v.text().c_str());
                else {
                    for (std::size_t i = 0; i + 4 <= v.raw.size() && i < 64; i += 4) {
                        const std::uint32_t u = (std::uint32_t(v.raw[i]) << 24) | (std::uint32_t(v.raw[i + 1]) << 16) | (std::uint32_t(v.raw[i + 2]) << 8) | v.raw[i + 3];
                        float f; std::memcpy(&f, &u, 4); std::printf(" %g", f);
                    }
                    static const bool hex = [] { char* e = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&e, &n, "PROBE_HEX") == 0 && e; std::free(e); return on; }();
                    if (hex) { // every raw byte (arrays)
                        std::printf("\n    raw %zu:", v.raw.size());
                        for (std::size_t i = 0; i < v.raw.size(); ++i) std::printf("%s%02X", i % 4 ? "" : " ", v.raw[i]);
                    }
                }
                std::printf("\n");
            }
        }
        return 0;
    }
    std::vector<std::uint64_t> keys;
    for (int i = 2; i < argc; ++i) keys.push_back(std::strtoull(argv[i], nullptr, 16));
    for (const auto& c : db.collections())
        for (const auto key : keys)
            if (const auto* v = c.own(key)) {
                const auto print = [&](std::span<const std::uint8_t> b) {
                    if (b.size() < 4) { std::printf(" byte%d", b.empty() ? -1 : b[0]); return; }
                    const std::uint32_t u = (std::uint32_t(b[0]) << 24) | (std::uint32_t(b[1]) << 16) | (std::uint32_t(b[2]) << 8) | b[3];
                    float f; std::memcpy(&f, &u, 4);
                    std::printf(" [i=%d f=%g]", static_cast<int>(u), f);
                };
                std::printf("%016llX class=%s coll=%s type=%s:", static_cast<unsigned long long>(key), db.name(c.class_key).c_str(),
                            db.name(c.key).c_str(), db.name(v->type).c_str());
                if (v->array) for (const auto& item : v->array->items) print(item); else print(v->raw);
                std::printf("\n");
            }
    return 0;
}
