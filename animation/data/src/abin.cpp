#include "skate3/anim/abin.hpp"
#include "skate3/io/long_path.hpp"
#include <cstdio>
#include <fstream>
#include <iterator>

// Port of skate-data abin/{mod,reader,bank}.rs. Every read is bounds checked
// against the current record; offsets stay absolute file offsets.
namespace skate3::anim::abin {
namespace {

std::string hex(std::size_t value) {
    char text[32];
    std::snprintf(text, sizeof text, "0x%zx", value);
    return text;
}

std::size_t checked_add(std::size_t a, std::size_t b, std::size_t at, const char* what) {
    if (b > SIZE_MAX - a) throw Error(at, what);
    return a + b;
}

std::size_t checked_mul(std::size_t a, std::size_t b, std::size_t at, const char* what) {
    if (a != 0 && b > SIZE_MAX / a) throw Error(at, what);
    return a * b;
}

std::vector<PartEntry> read_parts(Reader r, std::size_t base, std::size_t table, std::size_t count, bool channel) {
    const std::size_t size = checked_mul(count, 4, base, "part table size overflow");
    r.take(base + table, size);
    std::vector<PartEntry> parts;
    parts.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t table_offset = base + table + 4 * i;
        const std::uint32_t word = r.u32(table_offset);
        const std::uint32_t relative = word & 0x00ffffffu;
        PartEntry entry{i, table_offset, word, static_cast<std::uint8_t>(word >> 24), std::nullopt};
        if (relative != 0) {
            AnimationPart part;
            part.offset = r.relative(base, relative, 16).begin;
            part.header_word = r.u32(part.offset);
            part.compressed_size = r.u32(part.offset + 4);
            part.compression_header_relative = r.u32(part.offset + 8);
            part.compressed_data_relative = r.u32(part.offset + 12);
            part.channel_count = static_cast<std::uint16_t>(((part.header_word >> 6) & 63) + 1);
            part.compression_header =
                r.relative(part.offset, part.compression_header_relative, part.header_word >> 12);
            part.compressed_data = r.relative(part.offset, part.compressed_data_relative, part.compressed_size);
            if (channel) part.channel_weights = r.relative(part.offset, 16, 4 * std::size_t{part.channel_count});
            entry.part = part;
        }
        parts.push_back(std::move(entry));
    }
    return parts;
}

// Clip::Init 827B8AB0 layout: loop translation +0, loop rotation +16, fps +32,
// frame count +36, base speed +40, attribute offset +44, flags +52, parts +56.
Clip read_clip(Reader r, const RecordHeader& h) {
    const std::size_t p = h.payload_offset;
    r.take(p, 56);
    Clip clip;
    clip.flags = r.u32(p + 52);
    clip.attribute_count = static_cast<std::uint8_t>(clip.flags);
    clip.attribute_offset = r.relative(p, r.u32(p + 44), 0).begin;
    clip.fps_bits = r.u32(p + 32);
    clip.frame_count_bits = r.u32(p + 36);
    clip.base_speed_bits = r.u32(p + 40);
    clip.loop_translation_words = r.words<4>(p);
    clip.loop_rotation_words = r.words<4>(p + 16);
    clip.parts = read_parts(r, p, 56, (clip.flags >> 8) & 31, (clip.flags & 0x20000000u) != 0);
    // RECOVERED, Clip::EvalBlendPose 82D26010..60C4: flags bits 13..17 count the
    // blend-pose streams; word +48 is the payload-relative offset of a table of
    // payload-relative stream offsets. A stream holds two FastString36 names
    // (BlendPoseBuffer::CreateStream 82D167F8's stream and mirror partner), a key
    // count at +48 and 4-byte keys at +52: int16 time (x 1/8191 of the clip
    // length, 822F8620) and uint16 pose id.
    const std::size_t stream_count = (clip.flags >> 13) & 31;
    if (stream_count != 0) {
        const std::size_t table = r.relative(p, r.u32(p + 48), 4 * stream_count).begin;
        clip.blend_pose_streams.reserve(stream_count);
        for (std::size_t k = 0; k < stream_count; ++k) {
            const std::size_t at = r.relative(p, r.u32(table + 4 * k), 52).begin;
            BlendPoseStream stream;
            stream.name_words = r.words<6>(at);
            stream.mirror_words = r.words<6>(at + 24);
            stream.name = r.name(at, 6);
            stream.mirror_name = r.name(at + 24, 6);
            const std::size_t keys = r.u32(at + 48);
            r.take(at + 52, checked_mul(keys, 4, at, "blend pose key size overflow"));
            stream.keys.reserve(keys);
            for (std::size_t i = 0; i < keys; ++i)
                stream.keys.push_back({static_cast<std::int16_t>(r.u16(at + 52 + 4 * i)), r.u16(at + 54 + 4 * i)});
            clip.blend_pose_streams.push_back(std::move(stream));
        }
    }
    return clip;
}

Hierarchy read_hierarchy(Reader r, std::size_t p) {
    Hierarchy h;
    h.offset = p;
    h.bone_count = r.u16(p);
    const std::size_t n = h.bone_count;
    const std::size_t count = r.u32(p + 4);
    const std::size_t part_bytes = checked_mul(count, 36, p, "hierarchy part count overflow");
    const std::size_t part_base = p + 8 + 8 * n;
    r.take(p + 8, 8 * n);
    r.take(part_base, part_bytes);
    const std::size_t name_base = part_base + part_bytes;
    r.take(name_base, 20 * n);
    h.parents.reserve(n);
    h.mirrors.reserve(n);
    h.bone_names.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const std::int32_t parent = r.i32(p + 8 + 4 * i);
        const std::int32_t mirror = r.i32(p + 8 + 4 * n + 4 * i);
        if (parent < -1 || parent >= static_cast<std::int32_t>(i) || mirror < -1 ||
            mirror >= static_cast<std::int32_t>(n))
            throw Error(p + 8 + 4 * i, "invalid parent or mirror index");
        h.parents.push_back(parent);
        h.mirrors.push_back(mirror);
        h.bone_names.push_back(r.name(name_base + 20 * i, 5));
    }
    h.parts.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t at = part_base + i * 36;
        HierarchyPart part;
        part.bone_count = r.u32(at + 24);
        part.sqt_offset = r.i32(at + 28);
        if (part.sqt_offset < 0 || static_cast<std::size_t>(part.sqt_offset) + part.bone_count > n)
            throw Error(at, "part extends outside skeleton output");
        part.name = r.name(at, 6);
        part.flags = r.u16(at + 32);
        part.encoded_id = r.u16(at + 34);
        h.parts.push_back(std::move(part));
    }
    h.has_trajectory = r.u16(p + 2) != 0;
    return h;
}

} // namespace

Error::Error(std::size_t offset, const std::string& message)
    : std::runtime_error("ABIN at " + hex(offset) + ": " + message), offset_(offset), message_(message) {}

Codec codec_from_word(std::uint32_t word) {
    switch (word) {
    case 0x00004452u: return Codec::raw;
    case 0x00524256u: return Codec::vbr;
    default: return Codec::other;
    }
}

std::string to_ascii_upper(std::string_view text) {
    std::string out(text);
    for (char& c : out)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return out;
}

Reader::Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes), begin_(0), end_(bytes.size()) {}
Reader::Reader(std::span<const std::uint8_t> bytes, std::size_t begin, std::size_t end)
    : bytes_(bytes), begin_(begin), end_(end) {}

Reader Reader::bounded(ByteRange range) const {
    if (range.end < range.begin) throw Error(range.begin, "reversed record range");
    take(range.begin, range.end - range.begin);
    return Reader(bytes_, range.begin, range.end);
}

std::span<const std::uint8_t> Reader::take(std::size_t offset, std::size_t size) const {
    const std::size_t end = checked_add(offset, size, offset, "read overflow");
    if (offset < begin_ || end > end_)
        throw Error(offset, "read size " + std::to_string(size) + " exceeds record " + hex(begin_) + ".." + hex(end_));
    return bytes_.subspan(offset, size);
}

std::uint8_t Reader::u8(std::size_t offset) const { return take(offset, 1)[0]; }

std::uint16_t Reader::u16(std::size_t offset) const {
    const auto b = take(offset, 2);
    return static_cast<std::uint16_t>(b[0] << 8 | b[1]);
}

std::uint32_t Reader::u32(std::size_t offset) const {
    const auto b = take(offset, 4);
    return std::uint32_t(b[0]) << 24 | std::uint32_t(b[1]) << 16 | std::uint32_t(b[2]) << 8 | b[3];
}

std::int32_t Reader::i32(std::size_t offset) const { return static_cast<std::int32_t>(u32(offset)); }

std::string Reader::name(std::size_t offset, std::size_t words) const {
    const auto raw = take(offset, checked_mul(words, 4, offset, "name size overflow"));
    static constexpr char alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_";
    std::string result;
    for (std::size_t w = 0; w < words; ++w) {
        std::uint32_t value = std::uint32_t(raw[4 * w]) << 24 | std::uint32_t(raw[4 * w + 1]) << 16 |
                              std::uint32_t(raw[4 * w + 2]) << 8 | raw[4 * w + 3];
        std::uint32_t divisor = 79235168u; // 38^5
        for (int digit_index = 0; digit_index < 6; ++digit_index) {
            const std::uint32_t digit = value / divisor;
            value %= divisor;
            if (digit == 0) {
                if (value != 0) throw Error(offset, "invalid FastString padding");
                break;
            }
            if (digit - 1 >= sizeof alphabet - 1) throw Error(offset, "invalid FastString digit");
            result.push_back(alphabet[digit - 1]);
            divisor /= 38;
        }
    }
    return result;
}

ByteRange Reader::relative(std::size_t base, std::uint32_t offset, std::size_t size) const {
    const std::size_t start = checked_add(base, offset, base, "relative offset overflow");
    take(start, size);
    return {start, start + size};
}

bool Hierarchy::compatible_with(const Hierarchy& other) const {
    return bone_count == other.bone_count && has_trajectory == other.has_trajectory && parents == other.parents &&
           mirrors == other.mirrors && bone_names == other.bone_names && parts == other.parts;
}

Bank Bank::load(const std::filesystem::path& path) {
    skate3::io::ifstream file(path, std::ios::binary);
    if (!file) throw Error(0, path.string() + ": cannot open file");
    std::vector<std::uint8_t> bytes = skate3::io::read_rest(file); // 64 KB reads (performance)
    if (file.bad()) throw Error(0, path.string() + ": read failed");
    return parse(std::move(bytes));
}

Bank Bank::parse(std::vector<std::uint8_t> bytes) {
    Bank bank;
    bank.bytes_ = std::move(bytes);
    const Reader reader(bank.bytes_);
    const std::size_t end = reader.u32(0);
    if (reader.u32(4) != 1 || end < 48 || end > bank.bytes_.size()) throw Error(0, "invalid type1 bank wrapper");
    std::size_t at = 48;
    while (at < end) {
        const std::size_t size = reader.u32(at);
        if (size < 48 || size % 16 != 0 || size > end - at) throw Error(at, "invalid record size/alignment");
        const Reader r = reader.bounded({at, at + size});
        RecordHeader header;
        header.name = r.name(at + 16, 6);
        header.name_words = r.words<6>(at + 16);
        header.offset = at;
        header.size = size;
        header.payload_offset = (at + 55) & ~std::size_t{15};
        header.type_id = r.u32(at + 4);
        header.codec_word = r.u32(at + 8);
        header.guid = r.u32(at + 12);
        RecordData data = Opaque{};
        const std::size_t p = header.payload_offset;
        switch (header.type_id) {
        case 2: data = read_clip(r, header); break;
        case 3: data = Pose{read_parts(r, p, 4, r.u32(p), false)}; break;
        case 4: data = read_hierarchy(r, p); break;
        case 5: {
            const std::uint32_t n = r.u32(p);
            const std::size_t bytes_needed = checked_mul(n, 112, at, "physics bone size overflow");
            data = PhysicsPose{n, r.relative(p, 16, bytes_needed)};
            break;
        }
        default: break;
        }
        const std::size_t index = bank.records_.size();
        // SetDBContent 82D1B428..45C overwrites map entries in file order.
        // Clips also participate in the animation-tree map, poses do not.
        switch (header.type_id) {
        case 2:
            bank.clips_[header.name] = index;
            bank.animations_[header.name] = index;
            break;
        case 3: bank.poses_[header.name] = index; break;
        case 4: bank.hierarchy_ = index; break;
        case 6: case 7: case 8: case 9: case 10: case 11: bank.animations_[header.name] = index; break;
        default: break;
        }
        bank.offsets_[at] = index;
        bank.records_.push_back(Record{std::move(header), std::move(data)});
        at += size;
    }
    bank.wrapper_bytes = end;
    bank.trailer = {end, bank.bytes_.size()};
    return bank;
}

const Record* Bank::record_at(std::size_t offset) const {
    const auto it = offsets_.find(offset);
    return it == offsets_.end() ? nullptr : &records_[it->second];
}

const Record* Bank::animation(std::string_view name) const {
    const auto it = animations_.find(to_ascii_upper(name));
    return it == animations_.end() ? nullptr : &records_[it->second];
}

RecordView<Clip> Bank::clip(std::string_view name) const {
    const auto it = clips_.find(to_ascii_upper(name));
    if (it == clips_.end()) return {};
    const Record& record = records_[it->second];
    return {&record.header, std::get_if<Clip>(&record.data)};
}

RecordView<Pose> Bank::pose(std::string_view name) const {
    const auto it = poses_.find(to_ascii_upper(name));
    if (it == poses_.end()) return {};
    const Record& record = records_[it->second];
    return {&record.header, std::get_if<Pose>(&record.data)};
}

const Hierarchy* Bank::hierarchy() const {
    return hierarchy_ ? std::get_if<Hierarchy>(&records_[*hierarchy_].data) : nullptr;
}

void Bank::validate_positional_parts() const {
    const Hierarchy* h = hierarchy();
    if (!h) throw Error(0, "missing hierarchy");
    for (const Record& record : records_) {
        const std::vector<PartEntry>* parts = nullptr;
        if (const auto* clip = std::get_if<Clip>(&record.data)) parts = &clip->parts;
        else if (const auto* pose = std::get_if<Pose>(&record.data)) parts = &pose->parts;
        else continue;
        if (parts->size() != h->parts.size()) throw Error(record.header.offset, "part table differs from full hierarchy");
        for (std::size_t i = 0; i < parts->size(); ++i) {
            const auto& part = (*parts)[i].part;
            if (part && part->channel_count != h->parts[i].bone_count)
                throw Error(part->offset, "part channel count differs from hierarchy");
        }
    }
}

} // namespace skate3::anim::abin
