// Stategraph decoder (ReadElement 82C15DE0, BinaryAttributeMap 82C14F38) and
// the BinaryAttributeMap key hash 82B92B98. RECOVERED per the Rust reference
// skate-data state_graph.rs / state_graph/attributes.rs.
#include "skate3/anim/state_graph.hpp"
#include "skate3/io/long_path.hpp"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <utility>

namespace skate3::anim::graph {
namespace {

std::string hex(std::size_t value) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%zX", value);
    return buffer;
}

// Strict UTF-8 validation (as Rust std::str::from_utf8): overlong forms,
// surrogates and code points above U+10FFFF are rejected.
bool valid_utf8(std::span<const std::uint8_t> s) {
    std::size_t i = 0;
    while (i < s.size()) {
        const std::uint8_t b = s[i];
        if (b < 0x80) { ++i; continue; }
        std::size_t length;
        std::uint8_t low = 0x80, high = 0xBF;
        if (b >= 0xC2 && b <= 0xDF) length = 2;
        else if (b == 0xE0) { length = 3; low = 0xA0; }
        else if (b == 0xED) { length = 3; high = 0x9F; }
        else if (b >= 0xE1 && b <= 0xEF) length = 3;
        else if (b == 0xF0) { length = 4; low = 0x90; }
        else if (b >= 0xF1 && b <= 0xF3) length = 4;
        else if (b == 0xF4) { length = 4; high = 0x8F; }
        else return false;
        if (s.size() - i < length) return false;
        if (s[i + 1] < low || s[i + 1] > high) return false;
        for (std::size_t k = 2; k < length; ++k)
            if (s[i + k] < 0x80 || s[i + k] > 0xBF) return false;
        i += length;
    }
    return true;
}

struct Reader {
    std::span<const std::uint8_t> bytes;
    std::size_t offset{};

    [[noreturn]] void fail(std::string_view message) const {
        throw GraphError("stategraph byte 0x" + hex(offset) + ": " + std::string(message));
    }
    std::span<const std::uint8_t> take(std::size_t count) {
        if (count > bytes.size() - offset) fail("truncated record");
        const auto begin = offset;
        offset += count;
        return bytes.subspan(begin, count);
    }
    std::uint32_t word() {
        const auto b = take(4);
        return std::uint32_t{b[0]} << 24 | std::uint32_t{b[1]} << 16 | std::uint32_t{b[2]} << 8 | std::uint32_t{b[3]};
    }
    std::string string() {
        std::size_t length = 0;
        while (offset + length < bytes.size() && bytes[offset + length] != 0) ++length;
        if (offset + length == bytes.size()) fail("unterminated string");
        const auto start = offset;
        const auto record = take(length + 1);
        // Native storage is bytes. The reference refuses unsupported encodings
        // explicitly instead of converting lossily; keep the same acceptance.
        if (!valid_utf8(record.first(length)))
            throw GraphError("stategraph byte 0x" + hex(start) + ": non-UTF-8 string");
        return std::string(reinterpret_cast<const char*>(record.data()), length);
    }
    std::pair<GraphElement, std::uint32_t> element() {
        GraphElement element;
        element.source_offset = offset;
        element.tag = string();
        const std::uint32_t attribute_count = word();
        // Each attribute requires at least two terminators, four bytes and one
        // byte. Bound allocations by actual input, not a guessed graph cap.
        if (attribute_count > (bytes.size() - offset) / 7) fail("attribute count exceeds remaining data");
        element.attributes.reserve(attribute_count);
        for (std::uint32_t i = 0; i < attribute_count; ++i) {
            GraphAttribute attribute;
            attribute.name = string();
            attribute.text = string();
            attribute.float_bits = word();
            attribute.boolean_byte = take(1)[0];
            element.attributes.push_back(std::move(attribute));
        }
        const std::uint32_t children = word();
        // A minimal child is one terminator and two four-byte counts.
        if (children > (bytes.size() - offset) / 9) fail("child count exceeds remaining data");
        return {std::move(element), children};
    }
};

void put_word(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value >> 24));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value));
}
void put_string(std::vector<std::uint8_t>& out, const std::string& text) {
    out.insert(out.end(), text.begin(), text.end());
    out.push_back(0);
}

void mix(std::uint32_t& a, std::uint32_t& b, std::uint32_t& c) {
    a = (a - b - c) ^ (c >> 13);
    b = (b - c - a) ^ (a << 8);
    c = (c - a - b) ^ (b >> 13);
    a = (a - b - c) ^ (c >> 12);
    b = (b - c - a) ^ (a << 16);
    c = (c - a - b) ^ (b >> 5);
    a = (a - b - c) ^ (c >> 3);
    b = (b - c - a) ^ (a << 10);
    c = (c - a - b) ^ (b >> 15);
}
std::uint32_t le_word(std::span<const std::uint8_t> b) {
    return std::uint32_t{b[0]} | std::uint32_t{b[1]} << 8 | std::uint32_t{b[2]} << 16 | std::uint32_t{b[3]} << 24;
}

} // namespace

StateGraph StateGraph::load(const std::filesystem::path& path) {
    skate3::io::ifstream in(path, std::ios::binary);
    if (!in) throw GraphError("Cannot read graph " + path.string());
    const std::vector<std::uint8_t> bytes = skate3::io::read_rest(in); // 64 KB reads (performance)
    if (in.bad()) throw GraphError("Cannot read graph " + path.string());
    try {
        return decode(bytes);
    } catch (const GraphError& error) {
        throw GraphError("Invalid graph " + path.string() + ": " + error.what());
    }
}

StateGraph StateGraph::decode(std::span<const std::uint8_t> bytes) {
    Reader reader{bytes, 0};
    auto [root, root_children] = reader.element();
    StateGraph graph;
    graph.elements.push_back(std::move(root));
    // The native reader recurses. An explicit stack preserves preorder and
    // permits deeply nested input without depending on the host stack size.
    std::vector<std::pair<std::size_t, std::uint32_t>> parents{{0, root_children}};
    while (!parents.empty()) {
        auto& [parent, remaining] = parents.back();
        if (remaining == 0) { parents.pop_back(); continue; }
        --remaining;
        const std::size_t parent_index = parent;
        auto [element, children] = reader.element();
        const std::size_t index = graph.elements.size();
        graph.elements[parent_index].children.push_back(index);
        graph.elements.push_back(std::move(element));
        parents.emplace_back(index, children);
    }
    if (reader.offset != bytes.size()) reader.fail("trailing bytes after the root element");
    return graph;
}

std::vector<std::uint8_t> StateGraph::encode() const {
    std::vector<std::uint8_t> out;
    if (elements.empty()) throw GraphError("Cannot encode an empty state graph");
    std::vector<std::size_t> stack{0};
    std::vector<bool> written(elements.size(), false);
    while (!stack.empty()) {
        const std::size_t index = stack.back();
        stack.pop_back();
        if (index >= elements.size() || written[index]) throw GraphError("Cannot encode a non-tree state graph");
        written[index] = true;
        const auto& element = elements[index];
        put_string(out, element.tag);
        put_word(out, static_cast<std::uint32_t>(element.attributes.size()));
        for (const auto& attribute : element.attributes) {
            put_string(out, attribute.name);
            put_string(out, attribute.text);
            put_word(out, attribute.float_bits);
            out.push_back(attribute.boolean_byte);
        }
        put_word(out, static_cast<std::uint32_t>(element.children.size()));
        for (auto child = element.children.rbegin(); child != element.children.rend(); ++child) stack.push_back(*child);
    }
    return out;
}

std::uint32_t key_hash(std::string_view text) {
    if (text.empty()) return 0;
    return byte_hash({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
}

std::uint32_t byte_hash(std::span<const std::uint8_t> bytes) {
    std::uint32_t a = 0x9e3779b9u, b = a, c = 0xabcdef00u;
    std::size_t position = 0;
    for (; bytes.size() - position >= 12; position += 12) {
        a += le_word(bytes.subspan(position, 4));
        b += le_word(bytes.subspan(position + 4, 4));
        c += le_word(bytes.subspan(position + 8, 4));
        mix(a, b, c);
    }
    c += static_cast<std::uint32_t>(bytes.size());
    const auto tail = bytes.subspan(position);
    for (std::size_t i = 0; i < tail.size(); ++i) {
        const std::uint32_t byte = tail[i];
        if (i <= 3) a += byte << (8 * i);
        else if (i <= 7) b += byte << (8 * (i - 4));
        else c += byte << (8 * (i - 7)); // tail bytes 8..10 land in c bits 8..31
    }
    mix(a, b, c);
    return c;
}

Attributes::Attributes(std::span<const GraphAttribute> attributes) {
    for (const auto& attribute : attributes) entries_.try_emplace(key_hash(attribute.name), &attribute);
}
const GraphAttribute* Attributes::get(std::string_view name) const {
    const auto found = entries_.find(key_hash(name));
    return found == entries_.end() ? nullptr : found->second;
}
std::optional<std::string_view> Attributes::text(std::string_view name) const {
    const auto* attribute = get(name);
    if (!attribute) return std::nullopt;
    return std::string_view(attribute->text);
}
std::uint8_t Attributes::boolean_byte(std::string_view name, std::uint8_t default_value) const {
    const auto* attribute = get(name);
    return attribute ? attribute->boolean_byte : default_value;
}
std::uint32_t Attributes::float_bits(std::string_view name, std::uint32_t default_value) const {
    const auto* attribute = get(name);
    return attribute ? attribute->float_bits : default_value;
}

} // namespace skate3::anim::graph
