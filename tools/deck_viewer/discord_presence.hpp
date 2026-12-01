#pragma once
// ==== discord ==== HOST (not a TU3 feature): Discord Rich Presence. While the game runs, the player's Discord profile shows
// "Playing Skate 3" (the Discord application's name) with the game's icon and, in a playtest build, the build number and a
// button to join the playtest Discord (user, 2026-11-14: "add discord rpc saying like skate 3 and while were doing playtesting
// show a link to click to join the discord to test the playtest / include the game icon i gave you for the app / and show the
// build number").
//
// Discord's local RPC, no library: the Discord app listens on the named pipes \\.\pipe\discord-ipc-0..9. Each message is a
// frame: opcode (uint32, little-endian), JSON length (uint32), UTF-8 JSON.
//   0 HANDSHAKE {"v":1,"client_id":ID} -> a FRAME {"cmd":"DISPATCH","evt":"READY",...}, or a CLOSE frame with the error
//                (4000 "Invalid Client ID")
//   1 FRAME     {"cmd":"SET_ACTIVITY","args":{"pid":PID,"activity":{...}},"nonce":N} -> a FRAME with the same nonce
//                (evt "ERROR" and data.message when Discord refuses the activity)
//   2 CLOSE, 3 PING (answered by 4 PONG with the same payload)
// Discord clears the activity when the pipe closes or the pid exits. A background thread connects, sets the activity once,
// answers pings and reconnects every 15 s while Discord is not running (or after it restarts); the game thread only starts it.
//
// The application (its name "Skate 3", its icon and the "icon" art asset) is made at discord.com/developers/applications;
// application_id is its Application ID (public, not a secret). Empty = no Discord status.
// Off with config.ini discord_status = off, with --no-discord, and in --hidden runs (tests) unless --discord.
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace discord_presence {

inline constexpr const char* application_id = "1571188180726579341"; // the user's "Skate 3" app (2026-11-14)
inline constexpr const char* playtest_invite_url = "https://discord.gg/CKrTgvYRrY";
inline constexpr const char* playtest_button_label = "Join the playtest Discord"; // Discord allows 32 characters
inline constexpr const char* large_image_key = "icon";                            // the application's art asset (the game icon)

enum Opcode : std::uint32_t { op_handshake = 0, op_frame = 1, op_close = 2, op_ping = 3, op_pong = 4 };

struct Button {
    std::string label, url;
};

struct Activity {
    std::string details, state;          // the text lines under the name (2..128 characters each; empty = left out)
    std::string large_image, large_text; // an art asset key and its hover text
    std::int64_t start_unix = 0;         // Discord counts "elapsed" from this Unix time; 0 = none
    std::vector<Button> buttons;         // at most 2
};

inline std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    for (const char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char escaped[8];
                std::snprintf(escaped, sizeof escaped, "\\u%04x", static_cast<unsigned>(c));
                out += escaped;
            } else {
                out += c;
            }
        }
    }
    return out;
}

inline std::string json_quote(std::string_view text) { return '"' + json_escape(text) + '"'; }

inline std::string activity_json(const Activity& activity) {
    std::string out = "{";
    const auto field = [&out](std::string_view key, const std::string& value) {
        if (out.size() > 1) out += ',';
        out += json_quote(key);
        out += ':';
        out += value;
    };
    if (!activity.details.empty()) field("details", json_quote(activity.details));
    if (!activity.state.empty()) field("state", json_quote(activity.state));
    if (activity.start_unix > 0) field("timestamps", "{\"start\":" + std::to_string(activity.start_unix) + "}");
    if (!activity.large_image.empty()) {
        std::string assets = "{\"large_image\":" + json_quote(activity.large_image);
        if (!activity.large_text.empty()) assets += ",\"large_text\":" + json_quote(activity.large_text);
        field("assets", assets + "}");
    }
    if (!activity.buttons.empty()) {
        std::string list = "[";
        for (std::size_t i = 0; i < activity.buttons.size() && i < 2; ++i) {
            if (i) list += ',';
            list += "{\"label\":" + json_quote(activity.buttons[i].label) + ",\"url\":" + json_quote(activity.buttons[i].url) + "}";
        }
        field("buttons", list + "]");
    }
    return out + "}";
}

inline std::string handshake_json(std::string_view client_id) { return "{\"v\":1,\"client_id\":" + json_quote(client_id) + "}"; }

inline std::string set_activity_json(const Activity& activity, unsigned long pid, std::string_view nonce) {
    return "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(pid) + ",\"activity\":" + activity_json(activity) +
           "},\"nonce\":" + json_quote(nonce) + "}";
}

inline std::string encode_frame(std::uint32_t opcode, std::string_view json) {
    std::string bytes(8 + json.size(), '\0');
    const auto length = static_cast<std::uint32_t>(json.size());
    std::memcpy(bytes.data(), &opcode, 4); // x86 / x64: little-endian, as Discord reads it
    std::memcpy(bytes.data() + 4, &length, 4);
    std::memcpy(bytes.data() + 8, json.data(), json.size());
    return bytes;
}

// The first "key": "text" string value in a JSON message (enough for Discord's evt / nonce / message); empty when absent or
// not a string (null).
inline std::string text_field(std::string_view json, std::string_view key) {
    const std::string needle = '"' + std::string(key) + '"';
    for (std::size_t at = json.find(needle); at != std::string_view::npos; at = json.find(needle, at + 1)) {
        std::size_t i = at + needle.size();
        while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) ++i;
        if (i >= json.size() || json[i] != ':') continue;
        ++i;
        while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) ++i;
        if (i >= json.size() || json[i] != '"') return {};
        std::string out;
        for (++i; i < json.size() && json[i] != '"'; ++i) {
            if (json[i] == '\\' && i + 1 < json.size()) ++i;
            out += json[i];
        }
        return out;
    }
    return {};
}

// What the game shows: the icon with "Skate 3" as its hover text and the time played; a playtest build (launch.bat's BUILD_ID)
// adds "Playtest build N" and the button to the playtest Discord.
inline Activity game_activity(const std::string& build_id, std::int64_t start_unix) {
    Activity activity;
    activity.large_image = large_image_key;
    activity.large_text = "Skate 3";
    activity.start_unix = start_unix;
    if (!build_id.empty()) {
        activity.details = "Playtest build " + build_id;
        activity.buttons.push_back({playtest_button_label, playtest_invite_url});
    }
    return activity;
}

// The playtest's build number: launch.bat's BUILD_ID (set before it starts the exe). Digits only, else empty (not a playtest).
inline std::string build_id_from_environment() {
    char* value = nullptr;
    std::size_t size = 0;
    std::string id;
    if (_dupenv_s(&value, &size, "BUILD_ID") == 0 && value) id = value;
    std::free(value);
    if (id.empty() || id.size() > 16 || !std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) return {};
    return id;
}

class Client {
public:
    struct Options {
        std::string client_id;
        Activity activity;
        std::wstring pipe_prefix = L"\\\\.\\pipe\\discord-ipc-"; // + 0..9 (tests use their own)
        std::chrono::milliseconds retry{15000};
        unsigned long pid = GetCurrentProcessId();
        bool log = true; // DISCORD lines on stdout (last_run.log in the playtest)
    };
    struct Status {
        int connections = 0, activities_set = 0, pongs = 0;
        bool gave_up = false; // Discord refused the application id or the activity: no retries
    };

    explicit Client(Options options) : options_(std::move(options)), thread_([this] { run(); }) {}
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    ~Client() {
        {
            std::lock_guard lock(mutex_);
            stop_ = true;
        }
        wake_.notify_all();
        if (thread_.joinable()) thread_.join(); // closing the pipe clears the status
    }

    Status status() const {
        std::lock_guard lock(mutex_);
        return status_;
    }

private:
    enum class Read { frame, idle, broken, stopped };

    bool stopping() const {
        std::lock_guard lock(mutex_);
        return stop_;
    }
    // Sleeps up to `time`; true (at once) when the client is stopping.
    bool pause(std::chrono::milliseconds time) {
        std::unique_lock lock(mutex_);
        return wake_.wait_for(lock, time, [this] { return stop_; });
    }
    void say(const std::string& line) const {
        if (options_.log) std::cout << ("DISCORD " + line + "\n") << std::flush;
    }

    HANDLE open_pipe() const {
        for (int i = 0; i < 10; ++i) {
            const std::wstring name = options_.pipe_prefix + std::to_wstring(i);
            const HANDLE pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (pipe != INVALID_HANDLE_VALUE) return pipe;
        }
        return INVALID_HANDLE_VALUE;
    }

    static bool write_frame(HANDLE pipe, std::uint32_t opcode, std::string_view json) {
        const std::string bytes = encode_frame(opcode, json);
        DWORD written = 0;
        return WriteFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size();
    }

    // n bytes within `timeout`, polling with PeekNamedPipe so a stop is never stuck behind a blocking ReadFile.
    Read read_exact(HANDLE pipe, char* out, DWORD n, std::chrono::milliseconds timeout) {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        DWORD got = 0;
        while (got < n) {
            DWORD available = 0;
            if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) return Read::broken;
            if (available == 0) {
                if (std::chrono::steady_clock::now() >= deadline) return got ? Read::broken : Read::idle;
                if (pause(std::chrono::milliseconds(20))) return Read::stopped;
                continue;
            }
            DWORD read = 0;
            if (!ReadFile(pipe, out + got, std::min(available, n - got), &read, nullptr) || read == 0) return Read::broken;
            got += read;
        }
        return Read::frame;
    }

    Read read_frame(HANDLE pipe, std::uint32_t& opcode, std::string& json, std::chrono::milliseconds timeout) {
        char header[8];
        if (const Read r = read_exact(pipe, header, 8, timeout); r != Read::frame) return r;
        std::uint32_t length = 0;
        std::memcpy(&opcode, header, 4);
        std::memcpy(&length, header + 4, 4);
        if (length > (1u << 20)) return Read::broken;
        json.assign(length, '\0');
        if (length == 0) return Read::frame;
        const Read r = read_exact(pipe, json.data(), length, std::chrono::milliseconds(5000));
        return r == Read::idle ? Read::broken : r;
    }

    // One connection: handshake, the activity, then pings until Discord goes away. True = give up for this run.
    bool session(HANDLE pipe) {
        using namespace std::chrono_literals;
        std::uint32_t opcode = 0;
        std::string json;
        if (!write_frame(pipe, op_handshake, handshake_json(options_.client_id))) return false;
        Read r = read_frame(pipe, opcode, json, 5000ms);
        if (r != Read::frame) {
            if (r != Read::stopped) say("no answer to the handshake: trying again later");
            return false;
        }
        if (opcode == op_close) {
            say("Discord refused the application id (" + text_field(json, "message") + "): no Discord status this run");
            return true;
        }
        if (text_field(json, "evt") != "READY") {
            say("unexpected answer to the handshake: trying again later");
            return false;
        }
        int connection = 0;
        {
            std::lock_guard lock(mutex_);
            connection = ++status_.connections;
        }
        const std::string nonce = std::to_string(++nonce_);
        if (!write_frame(pipe, op_frame, set_activity_json(options_.activity, options_.pid, nonce))) return false;
        for (;;) { // the answer carries the nonce; another DISPATCH before it is skipped
            r = read_frame(pipe, opcode, json, 5000ms);
            if (r != Read::frame) {
                if (r != Read::stopped) say("no answer to the status: trying again later");
                return false;
            }
            if (opcode == op_ping) {
                write_frame(pipe, op_pong, json);
                continue;
            }
            if (opcode == op_close) {
                say("Discord closed the connection (" + text_field(json, "message") + "): trying again later");
                return false;
            }
            if (text_field(json, "nonce") != nonce) continue;
            if (text_field(json, "evt") == "ERROR") {
                say("Discord refused the status (" + text_field(json, "message") + ")");
                return true;
            }
            break;
        }
        {
            std::lock_guard lock(mutex_);
            ++status_.activities_set;
        }
        say(connection == 1 ? "status set" : "status set again (Discord restarted)");
        for (;;) {
            if (pause(250ms)) return false;
            DWORD available = 0;
            if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
                say("Discord went away: trying again every " + std::to_string(options_.retry.count() / 1000) + " s");
                return false;
            }
            if (available == 0) continue;
            r = read_frame(pipe, opcode, json, 5000ms);
            if (r == Read::stopped) return false;
            if (r != Read::frame) {
                say("Discord went away: trying again every " + std::to_string(options_.retry.count() / 1000) + " s");
                return false;
            }
            if (opcode == op_ping) {
                if (write_frame(pipe, op_pong, json)) {
                    std::lock_guard lock(mutex_);
                    ++status_.pongs;
                }
            } else if (opcode == op_close) {
                say("Discord closed the connection (" + text_field(json, "message") + "): trying again later");
                return false;
            }
        }
    }

    void run() {
        bool said_waiting = false;
        while (!stopping()) {
            const HANDLE pipe = open_pipe();
            if (pipe == INVALID_HANDLE_VALUE) {
                if (!said_waiting) say("Discord is not running: trying again every " + std::to_string(options_.retry.count() / 1000) + " s");
                said_waiting = true;
                if (pause(options_.retry)) return;
                continue;
            }
            said_waiting = true; // after a session ends, its own line said what happened
            const bool give_up = session(pipe);
            CloseHandle(pipe);
            if (give_up) {
                std::lock_guard lock(mutex_);
                status_.gave_up = true;
                return;
            }
            if (pause(options_.retry)) return;
        }
    }

    Options options_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_ = false;
    Status status_;
    int nonce_ = 0;
    std::thread thread_; // last: everything above exists before run() starts
};

// The process's one client: map travel runs the viewer again, and the status stays up across it. `on` false, or no
// application id in this build: one DISCORD line and nothing else.
inline void start_once(bool on, const std::string& build_id) {
    static std::unique_ptr<Client> client;
    static bool started = false;
    if (started) return;
    started = true;
    if (!on) {
        std::cout << "DISCORD status off\n";
        return;
    }
    if (!*application_id) {
        std::cout << "DISCORD no Discord application id in this build: no status\n";
        return;
    }
    Client::Options options;
    options.client_id = application_id;
    options.activity = game_activity(build_id, static_cast<std::int64_t>(std::time(nullptr)));
    std::cout << "DISCORD status on: Skate 3" << (build_id.empty() ? std::string() : ", playtest build " + build_id + " with the playtest Discord button")
              << '\n';
    client = std::make_unique<Client>(std::move(options));
}

} // namespace discord_presence
