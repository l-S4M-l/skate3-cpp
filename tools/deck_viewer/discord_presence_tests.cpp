// ==== discord ==== discord_presence.hpp: the JSON it sends, and the client against a stand-in Discord on a private named pipe
// (never the real \\.\pipe\discord-ipc-N, so the test does not touch the Discord app on the machine running it).
#include "discord_presence.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (!ok) {
        std::printf("FAIL %s\n", what.c_str());
        ++failures;
    }
}

void check_equal(const std::string& got, const std::string& want, const std::string& what) {
    if (got != want) {
        std::printf("FAIL %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
        ++failures;
    }
}

bool read_all(HANDLE pipe, char* out, DWORD n) {
    DWORD got = 0;
    while (got < n) {
        DWORD read = 0;
        if (!ReadFile(pipe, out + got, n - got, &read, nullptr) || read == 0) return false;
        got += read;
    }
    return true;
}

bool server_read(HANDLE pipe, std::uint32_t& opcode, std::string& json) {
    char header[8];
    if (!read_all(pipe, header, 8)) return false;
    std::uint32_t length = 0;
    std::memcpy(&opcode, header, 4);
    std::memcpy(&length, header + 4, 4);
    json.assign(length, '\0');
    return length == 0 || read_all(pipe, json.data(), length);
}

bool server_write(HANDLE pipe, std::uint32_t opcode, const std::string& json) {
    const std::string bytes = discord_presence::encode_frame(opcode, json);
    DWORD written = 0;
    return WriteFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size();
}

template <class Condition>
bool wait_for(Condition condition, std::chrono::milliseconds limit) {
    const auto until = std::chrono::steady_clock::now() + limit;
    while (!condition()) {
        if (std::chrono::steady_clock::now() > until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

void json_tests() {
    using namespace discord_presence;
    check_equal(json_escape("a\"b\\c\nd\x01"), "a\\\"b\\\\c\\nd\\u0001", "json_escape");
    check_equal(activity_json(game_activity("296086", 1700000000)),
                "{\"details\":\"Playtest build 296086\",\"timestamps\":{\"start\":1700000000},"
                "\"assets\":{\"large_image\":\"icon\",\"large_text\":\"Skate 3\"},"
                "\"buttons\":[{\"label\":\"Join the playtest Discord\",\"url\":\"https://discord.gg/CKrTgvYRrY\"}]}",
                "playtest activity");
    check_equal(activity_json(game_activity("", 1700000000)),
                "{\"timestamps\":{\"start\":1700000000},\"assets\":{\"large_image\":\"icon\",\"large_text\":\"Skate 3\"}}",
                "dev build activity: no build number, no button");
    check(std::string(playtest_button_label).size() <= 32, "button label fits Discord's 32 characters");
    check_equal(handshake_json("123"), "{\"v\":1,\"client_id\":\"123\"}", "handshake");
    check_equal(set_activity_json(Activity{}, 42, "7"), "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":42,\"activity\":{}},\"nonce\":\"7\"}",
                "SET_ACTIVITY");
    check_equal(text_field("{\"cmd\":\"DISPATCH\",\"evt\" : \"READY\",\"nonce\":null}", "evt"), "READY", "text_field with spaces");
    check_equal(text_field("{\"evt\":null}", "evt"), "", "text_field null");
    check_equal(text_field("{\"data\":{\"message\":\"say \\\"hi\\\"\"}}", "message"), "say \"hi\"", "text_field escapes");
    const std::string bytes = encode_frame(op_ping, "{}");
    check(bytes.size() == 10 && bytes[0] == 3 && bytes[4] == 2 && bytes.substr(8) == "{}", "frame header: opcode, length, JSON");
}

void pipe_tests() {
    using namespace discord_presence;
    const std::wstring prefix = L"\\\\.\\pipe\\skate3-discord-test-" + std::to_wstring(GetCurrentProcessId()) + L"-";
    const std::wstring name = prefix + L"0";
    const auto make_server = [&name] {
        return CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                                PIPE_UNLIMITED_INSTANCES, 1 << 16, 1 << 16, 0, nullptr);
    };
    HANDLE server = make_server();
    check(server != INVALID_HANDLE_VALUE, "stand-in pipe created");
    if (server == INVALID_HANDLE_VALUE) return;

    Client::Options options;
    options.client_id = "123456789012345678";
    options.activity = game_activity("296086", 1700000000);
    options.pipe_prefix = prefix;
    options.retry = std::chrono::milliseconds(100);
    options.pid = 4242;
    options.log = false;
    const std::string want_activity = set_activity_json(options.activity, 4242, "1");
    auto client = std::make_unique<Client>(options);

    // 1. Handshake, READY, the activity (another DISPATCH arrives before its answer), a ping.
    const BOOL connected = ConnectNamedPipe(server, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED;
    check(connected != FALSE, "client connected");
    std::uint32_t opcode = 99;
    std::string json;
    check(server_read(server, opcode, json) && opcode == op_handshake, "handshake frame");
    check_equal(json, handshake_json(options.client_id), "handshake JSON");
    server_write(server, op_frame, "{\"cmd\":\"DISPATCH\",\"data\":{\"v\":1},\"evt\":\"READY\",\"nonce\":null}");
    check(server_read(server, opcode, json) && opcode == op_frame, "SET_ACTIVITY frame");
    check_equal(json, want_activity, "SET_ACTIVITY JSON");
    server_write(server, op_frame, "{\"cmd\":\"DISPATCH\",\"data\":{},\"evt\":\"ACTIVITY_JOIN\",\"nonce\":null}");
    server_write(server, op_frame, "{\"cmd\":\"SET_ACTIVITY\",\"data\":{},\"evt\":null,\"nonce\":\"1\"}");
    check(wait_for([&] { return client->status().activities_set == 1; }, std::chrono::seconds(5)), "status set");
    server_write(server, op_ping, "{\"n\":5}");
    check(server_read(server, opcode, json) && opcode == op_pong && json == "{\"n\":5}", "ping answered with the same payload");

    // 2. Discord restarts: the client comes back, and a refused application id stops it for good.
    FlushFileBuffers(server);
    DisconnectNamedPipe(server);
    CloseHandle(server);
    server = make_server();
    const BOOL reconnected = ConnectNamedPipe(server, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED;
    check(reconnected != FALSE, "client reconnected after Discord went away");
    check(server_read(server, opcode, json) && opcode == op_handshake, "second handshake");
    server_write(server, op_close, "{\"code\":4000,\"message\":\"Invalid Client ID\"}");
    check(wait_for([&] { return client->status().gave_up; }, std::chrono::seconds(5)), "refused id: gave up");
    const auto status = client->status();
    check(status.connections == 1 && status.activities_set == 1 && status.pongs == 1, "one session, one status, one pong");
    const auto stop_began = std::chrono::steady_clock::now();
    client.reset();
    check(std::chrono::steady_clock::now() - stop_began < std::chrono::seconds(1), "stops at once");
    DisconnectNamedPipe(server);
    CloseHandle(server);

    // 3. No Discord running: waiting out the 15 s retry never holds up the game's exit.
    Client::Options none = options;
    none.pipe_prefix = prefix + L"none-";
    none.retry = std::chrono::milliseconds(15000);
    auto idle = std::make_unique<Client>(none);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const auto idle_stop = std::chrono::steady_clock::now();
    idle.reset();
    check(std::chrono::steady_clock::now() - idle_stop < std::chrono::seconds(1), "stops at once while waiting for Discord");
}

} // namespace

int main() {
    std::thread([] { // a hung pipe read must fail the test, not stall ctest
        std::this_thread::sleep_for(std::chrono::seconds(30));
        std::printf("FAIL timed out\n");
        std::fflush(stdout);
        std::_Exit(3);
    }).detach();
    json_tests();
    pipe_tests();
    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("discord_presence: all passed\n");
    return 0;
}
