// `Csis` (csiscore): the systems of function, class and global-variable descriptors that `.csi`
// (`MOIR`) files declare, the handles bound to them by CRC and name, and the client lists that
// connect the game's calls to the AEMS modules subscribed to them.
//
// Handles keep the native `{mpPrivate, mKey}` pair: `private_` is the descriptor's index plus one
// (0 is a null pointer) and `key` the descriptor's `crcAndKey` word, so a stale or unbound handle
// fails exactly as natively (-3, -6).
// C++ port of skate2-audio `csis.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace skate3::viewer::audio::rwac::csis {

// `Csis::Result` values.
inline constexpr std::int32_t OK = 0;
inline constexpr std::int32_t ERROR_ALLOC = -1;
inline constexpr std::int32_t ERROR_STALE = -3;
inline constexpr std::int32_t ERROR_NO_CLIENTS = -4;
// (Csis ERROR_NOT_FOUND; renamed because winerror.h defines ERROR_NOT_FOUND as a macro.)
inline constexpr std::int32_t ERROR_NOTFOUND = -5;
inline constexpr std::int32_t ERROR_UNBOUND = -6;

// `Csis::InterfaceHandleData` (`FunctionHandle`, `ClassHandle`, `GlobalVariableHandle`).
// (`private` is a C++ keyword: the field is `private_`.)
struct Handle {
    std::uint32_t private_{};
    std::int32_t key{};
    friend bool operator==(const Handle&, const Handle&) = default;
};

// `Csis::InterfaceId`.
struct InterfaceId {
    std::string_view name;
    std::int16_t system_crc{};
    std::int16_t interface_crc{};
};

enum class DescKind { Function, Class, Global };

// A subscriber: an AEMS module's class constructor client, or a state inside a module instance
// (`instance`, byte offset of the state in the instance).
namespace client {
struct ModuleConstructor { std::size_t bank{}; std::size_t module{}; friend bool operator==(const ModuleConstructor&, const ModuleConstructor&) = default; };
struct Destructor { std::size_t instance{}; std::size_t state{}; friend bool operator==(const Destructor&, const Destructor&) = default; };
struct Global { std::size_t instance{}; std::size_t state{}; friend bool operator==(const Global&, const Global&) = default; };
struct ClassData { std::size_t instance{}; std::size_t state{}; friend bool operator==(const ClassData&, const ClassData&) = default; };
struct Function { std::size_t instance{}; std::size_t state{}; friend bool operator==(const Function&, const Function&) = default; };
} // namespace client

using Client = std::variant<client::ModuleConstructor, client::Destructor, client::Global, client::ClassData, client::Function>;

// `CsisDef::FunctionDesc` (functions and classes) and `CsisDef::GlobalVariableDesc`.
struct Desc {
    DescKind kind{};
    std::string name;
    std::int16_t crc{};
    // `u.key` as a word: `crc << 16 | key`, -1 once unsubscribed.
    std::int32_t key_word{};
    // `clients`, head first (constructor clients for a class).
    std::vector<Client> clients;
    // `curVal` (globals).
    std::int32_t value{};
};

// Rust `std::ops::Range<usize>`.
struct IndexRange {
    std::size_t start{};
    std::size_t end{};
};

// `CsisDef::SystemDesc`.
struct SystemDesc {
    std::string name;
    std::int16_t crc{};
    IndexRange functions;
    IndexRange classes;
    IndexRange globals;
};

// `Csis::ClassData`.
struct ClassData {
    std::size_t desc{};
    std::int32_t ref_count{};
    // `mUpdateClients` and `mDestroyClients`, head first.
    std::vector<Client> update_clients;
    std::vector<Client> destroy_clients;
};

// Rust `Result<usize, i32>` of `Csis::validate`: the descriptor index, or the error.
struct Validated {
    std::optional<std::size_t> desc;
    std::int32_t error{};
    explicit operator bool() const { return desc.has_value(); }
};

namespace detail {
inline std::optional<std::uint16_t> be16(std::span<const std::uint8_t> bytes, std::size_t at) {
    if (at > bytes.size() || bytes.size() - at < 2) return std::nullopt;
    return static_cast<std::uint16_t>((bytes[at] << 8) | bytes[at + 1]);
}

inline std::optional<std::uint32_t> be32(std::span<const std::uint8_t> bytes, std::size_t at) {
    if (at > bytes.size() || bytes.size() - at < 4) return std::nullopt;
    return (std::uint32_t{bytes[at]} << 24) | (std::uint32_t{bytes[at + 1]} << 16) | (std::uint32_t{bytes[at + 2]} << 8) |
           std::uint32_t{bytes[at + 3]};
}

// (Rust: `String::from_utf8_lossy`; the names are ASCII.)
inline std::optional<std::string> c_string(std::span<const std::uint8_t> bytes, std::size_t at) {
    if (at > bytes.size()) return std::nullopt;
    const auto tail = bytes.subspan(at);
    const auto end = std::find(tail.begin(), tail.end(), std::uint8_t{0});
    if (end == tail.end()) return std::nullopt;
    return std::string(tail.begin(), end);
}
} // namespace detail

class Csis {
public:
    std::vector<Desc> descs;

private:
    std::vector<SystemDesc> systems;
    // `gSystems`, head first (indices into `systems`).
    std::vector<std::size_t> order;
    // `gUniqueKeyId`.
    std::int16_t unique_key{0};

public:
    // `Class*` arena: a class pointer is its index plus one.
    std::vector<std::optional<ClassData>> classes;

    Csis() = default;

    // `Csis::System::Subscribe` 0x829b20c0: the descriptors follow the 40-byte header
    // (12-byte function and class descriptors, 16-byte globals); each takes the next unique key
    // (wrapping to 1 past 0x7FFF), and the system is pushed on the head of `gSystems`.
    std::optional<std::size_t> subscribe(std::string_view name, std::span<const std::uint8_t> file) {
        if (file.size() < 4 || std::memcmp(file.data(), "MOIR", 4) != 0) return std::nullopt;
        const auto num_functions_raw = detail::be16(file, 0x0A);
        if (!num_functions_raw) return std::nullopt;
        const auto num_functions = std::size_t{*num_functions_raw};
        const auto num_classes_raw = detail::be16(file, 0x0C);
        if (!num_classes_raw) return std::nullopt;
        const auto num_classes = std::size_t{*num_classes_raw};
        const auto num_globals_raw = detail::be16(file, 0x0E);
        if (!num_globals_raw) return std::nullopt;
        const auto num_globals = std::size_t{*num_globals_raw};
        const auto crc_raw = detail::be16(file, 0x10);
        if (!crc_raw) return std::nullopt;
        const auto crc = static_cast<std::int16_t>(*crc_raw);
        const auto next_key = [](Csis& csis) {
            auto key = static_cast<std::int16_t>(static_cast<std::uint16_t>(csis.unique_key) + 1u);
            if (key < 0) key = 1;
            csis.unique_key = key;
            return key;
        };
        std::size_t offset = 40;
        const auto add = [&](Csis& csis, DescKind kind, std::size_t count) -> std::optional<IndexRange> {
            const auto start = csis.descs.size();
            for (std::size_t i = 0; i < count; ++i) {
                std::uint32_t name_at = 0;
                std::size_t crc_at = 0;
                std::int32_t value = 0;
                if (kind == DescKind::Global) {
                    const auto n = detail::be32(file, offset + 8);
                    if (!n) return std::nullopt;
                    const auto v = detail::be32(file, offset + 4);
                    if (!v) return std::nullopt;
                    name_at = *n;
                    crc_at = offset + 12;
                    value = static_cast<std::int32_t>(*v);
                } else {
                    const auto n = detail::be32(file, offset + 4);
                    if (!n) return std::nullopt;
                    name_at = *n;
                    crc_at = offset + 8;
                    value = 0;
                }
                const auto desc_crc_raw = detail::be16(file, crc_at);
                if (!desc_crc_raw) return std::nullopt;
                const auto desc_crc = static_cast<std::int16_t>(*desc_crc_raw);
                const auto key = next_key(csis);
                auto desc_name = detail::c_string(file, static_cast<std::size_t>(name_at));
                if (!desc_name) return std::nullopt;
                csis.descs.push_back(Desc{
                    kind,
                    std::move(*desc_name),
                    desc_crc,
                    static_cast<std::int32_t>((static_cast<std::uint32_t>(static_cast<std::int32_t>(desc_crc)) << 16) |
                                              std::uint32_t{static_cast<std::uint16_t>(key)}),
                    {},
                    value,
                });
                offset += kind == DescKind::Global ? 16 : 12;
            }
            return IndexRange{start, csis.descs.size()};
        };
        const auto functions = add(*this, DescKind::Function, num_functions);
        if (!functions) return std::nullopt;
        const auto classes_range = add(*this, DescKind::Class, num_classes);
        if (!classes_range) return std::nullopt;
        const auto globals = add(*this, DescKind::Global, num_globals);
        if (!globals) return std::nullopt;
        systems.push_back(SystemDesc{std::string(name), crc, *functions, *classes_range, *globals});
        const auto index = systems.size() - 1;
        order.insert(order.begin(), index);
        return index;
    }

    // PC port: [`Self::subscribe`] with the system behind every other, so a lookup by name keeps
    // finding the classes subscribed before it (a second game's interface).
    [[nodiscard]] std::optional<std::size_t> subscribe_last(std::string_view name, std::span<const std::uint8_t> file) {
        const auto index = subscribe(name, file);
        if (!index) return std::nullopt;
        std::erase(order, *index);
        order.push_back(*index);
        return index;
    }

    // PC port: whether a system was subscribed under `name`.
    [[nodiscard]] bool has_system(std::string_view name) const {
        return std::any_of(systems.begin(), systems.end(), [&](const SystemDesc& system) { return system.name == name; });
    }

    // PC port: [`Self::find`] within the system subscribed under `system`.
    [[nodiscard]] std::optional<std::pair<std::int16_t, std::int16_t>> find_in(std::string_view system_name, DescKind kind,
                                                                              std::string_view name) const {
        const auto system = std::find_if(systems.begin(), systems.end(), [&](const SystemDesc& candidate) { return candidate.name == system_name; });
        if (system == systems.end()) return std::nullopt;
        const auto range = range_of(*system, kind);
        for (std::size_t index = range.start; index < range.end; ++index)
            if (descs[index].name == name) return std::pair{system->crc, descs[index].crc};
        return std::nullopt;
    }

    std::optional<std::string_view> system_name(std::size_t index) const {
        if (index >= systems.size()) return std::nullopt;
        return std::string_view(systems[index].name);
    }

    // `Csis::SetHandle` 0x829b25e0 / 0x829b26f0 (`SetFast`, `Set`): the systems whose CRC
    // matches are searched first, then every system; a descriptor matches on its CRC and name.
    std::int32_t set_handle(Handle& handle, DescKind kind, InterfaceId id) const {
        for (const bool try_unmatched : {false, true}) {
            for (const auto system_index : order) {
                const auto& system = systems[system_index];
                if (system.crc != id.system_crc && !try_unmatched) continue;
                const auto range = range_of(system, kind);
                for (std::size_t index = range.start; index < range.end; ++index) {
                    const auto& desc = descs[index];
                    if (desc.crc == id.interface_crc && desc.name == id.name) {
                        handle = Handle{static_cast<std::uint32_t>(index) + 1, desc.key_word};
                        return OK;
                    }
                }
            }
        }
        return ERROR_NOTFOUND;
    }

    // The handle check every `*Fast` call starts with: the descriptor, or the error (a stale
    // handle is cleared to `{0, -3}`).
    Validated validate(Handle& handle) const {
        if (handle.key < 0) return Validated{std::nullopt, handle.key};
        if (handle.private_ == 0) return Validated{std::nullopt, ERROR_UNBOUND};
        const auto index = static_cast<std::size_t>(handle.private_) - 1;
        if (index >= descs.size() || descs[index].key_word != handle.key) {
            handle = Handle{0, ERROR_STALE};
            return Validated{std::nullopt, ERROR_STALE};
        }
        return Validated{index, 0};
    }

    // `Function::SubscribeFast` 0x829b29c8 (also classes' constructor clients): head insertion.
    std::int32_t subscribe_client(Handle& handle, const Client& c) {
        const auto valid = validate(handle);
        if (!valid) return valid.error;
        auto& clients = descs[*valid.desc].clients;
        clients.insert(clients.begin(), c);
        return OK;
    }

    // `Function::UnsubscribeFast` 0x829b2a40 / `GlobalVariable::UnsubscribeFast` 0x829b2e08.
    std::int32_t unsubscribe_client(Handle& handle, const Client& c) {
        const auto valid = validate(handle);
        if (!valid) return valid.error;
        auto& clients = descs[*valid.desc].clients;
        if (const auto at = std::find(clients.begin(), clients.end(), c); at != clients.end()) clients.erase(at);
        return OK;
    }

    // `ClassData` allocation for `Class::CreateInstanceFast` (refcount 1, no clients).
    std::uint32_t alloc_class(std::size_t desc) {
        ClassData data{desc, 1, {}, {}};
        for (std::size_t slot = 0; slot < classes.size(); ++slot) {
            if (!classes[slot]) {
                classes[slot] = std::move(data);
                return static_cast<std::uint32_t>(slot) + 1;
            }
        }
        classes.push_back(std::move(data));
        return static_cast<std::uint32_t>(classes.size());
    }

    [[nodiscard]] const ClassData* class_(std::uint32_t class_id) const {
        if (class_id == 0) return nullptr;
        const auto index = static_cast<std::size_t>(class_id) - 1;
        if (index >= classes.size() || !classes[index]) return nullptr;
        return &*classes[index];
    }

    ClassData* class_mut(std::uint32_t class_id) {
        if (class_id == 0) return nullptr;
        const auto index = static_cast<std::size_t>(class_id) - 1;
        if (index >= classes.size() || !classes[index]) return nullptr;
        return &*classes[index];
    }

    // The refcount drop shared by `ReleaseFast` and the `Unsubscribe*Fast` calls: the class is
    // freed at zero.
    void drop_class_ref(std::uint32_t class_id) {
        auto* data = class_mut(class_id);
        if (!data) return;
        data->ref_count -= 1;
        if (data->ref_count == 0) classes[static_cast<std::size_t>(class_id) - 1] = std::nullopt;
    }

    // `Class::SubscribeDestructorFast` 0x829b2430 / `SubscribeMemberDataFast` 0x829b2508.
    void subscribe_class(std::uint32_t class_id, const Client& c, bool destructor) {
        if (auto* data = class_mut(class_id)) {
            auto& list = destructor ? data->destroy_clients : data->update_clients;
            list.insert(list.begin(), c);
            data->ref_count += 1;
        }
    }

    // `Class::UnsubscribeDestructorFast` 0x829b2470 / `UnsubscribeMemberDataFast` 0x829b2548.
    void unsubscribe_class(std::uint32_t class_id, const Client& c, bool destructor) {
        if (auto* data = class_mut(class_id)) {
            auto& list = destructor ? data->destroy_clients : data->update_clients;
            if (const auto at = std::find(list.begin(), list.end(), c); at != list.end()) list.erase(at);
        }
        drop_class_ref(class_id);
    }

    // The handle a game-side `ClassHandle::Set(&handle, &Id)` binds, for an interface found by
    // name in any system.
    [[nodiscard]] std::optional<std::pair<std::int16_t, std::int16_t>> find(DescKind kind, std::string_view name) const {
        for (const auto system_index : order) {
            const auto& system = systems[system_index];
            const auto range = range_of(system, kind);
            for (std::size_t index = range.start; index < range.end; ++index)
                if (descs[index].name == name) return std::pair{system.crc, descs[index].crc};
        }
        return std::nullopt;
    }

private:
    // The `match kind { Function => system.functions, ... }` every lookup starts with.
    static IndexRange range_of(const SystemDesc& system, DescKind kind) {
        switch (kind) {
        case DescKind::Function: return system.functions;
        case DescKind::Class: return system.classes;
        case DescKind::Global: return system.globals;
        }
        return system.globals;
    }
};

} // namespace skate3::viewer::audio::rwac::csis
