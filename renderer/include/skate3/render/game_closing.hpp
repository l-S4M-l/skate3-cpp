#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace skate3::render {

// ==== closing ==== (user, 2026-12-01: "the game when closing just freezes, make sure the game actually handles its closes so it
// doesnt just hang when you click close"). The window's close (the title bar's X, Alt+F4, the launcher's close) ends the game:
// the window hides at once (viewer/src/win32_window.cpp WM_CLOSE calls game_closing_requested) and the game saves and shuts down
// behind it. What held the process up, with its window still on screen and "not responding" (Windows logged the hangs):
//  - a map pipeline compile still running on the renderer's worker threads (a frame feature variant after a settings change took
//    27..46 s in the driver, the start-up compile of a cold cache ~70 s): the renderer's teardown waited for it. A renderer
//    destroyed while the game closes now leaves it running (vk_renderer.cpp ~VulkanRenderer: the renderer is kept, its threads
//    use it) and says so here (compiles_left_running); the host ends the process once its output is flushed
//    (end_process_if_compiles_left: TerminateProcess, so no DLL unload or static destructor runs under the compile's threads).
//  - a close during a load: the loading screen's tick threw "Window closed while loading" and the run ended as an error (the
//    playtest's "The game closed with an error" box); main.cpp now ends that run as a normal quit.
//  - anything else that never returns: a watchdog ends the process kCloseGrace after the close (held while the game shows a
//    message box of its own after the run, close_watchdog_hold).
inline constexpr std::chrono::seconds kCloseGrace{30};

namespace closing_detail {
struct State {
    std::atomic<bool> closing{false};
    std::atomic<bool> compiles_left{false};
    std::atomic<bool> held{false};
    std::atomic<std::int64_t> deadline_ms{0}; // steady clock, ms
};
inline State& state() { static State s; return s; }
inline std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline void flush_output() { std::cout.flush(); std::cerr.flush(); std::fflush(nullptr); }
} // namespace closing_detail

// The game's window was closed: the run ends and so does the process (a renderer destroyed from now on leaves a running compile).
inline bool game_closing() { return closing_detail::state().closing.load(std::memory_order_acquire); }

// The game's window got its close. by_player (the title bar's X, Alt+F4, the launcher): the first such call arms the watchdog.
// The game's own close (Win32Window::close: a --frames run's end, a finished Cosmetic Builder run, a rendered demo) arms none,
// as a video may still be finishing.
inline void game_closing_requested(bool by_player) {
    auto& s = closing_detail::state();
    s.closing.store(true, std::memory_order_release);
    if (!by_player || s.deadline_ms.load() != 0) return;
    s.deadline_ms.store(closing_detail::now_ms() + std::chrono::duration_cast<std::chrono::milliseconds>(kCloseGrace).count());
#ifdef _WIN32
    std::thread([] {
        auto& st = closing_detail::state();
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            if (st.held.load() || closing_detail::now_ms() < st.deadline_ms.load()) continue;
            std::cout << "SHUTDOWN the game was still running " << kCloseGrace.count() << " s after its window closed: ended\n";
            closing_detail::flush_output();
            TerminateProcess(GetCurrentProcess(), 0);
        }
    }).detach();
#endif
}

// While the game shows its own message box after the run (the player reads it), the watchdog waits; released, it gives the rest
// of the exit a fresh grace.
inline void close_watchdog_hold(bool hold) {
    auto& s = closing_detail::state();
    if (!hold && s.deadline_ms.load() != 0) // armed: a fresh grace from here
        s.deadline_ms.store(closing_detail::now_ms() + std::chrono::duration_cast<std::chrono::milliseconds>(kCloseGrace).count());
    s.held.store(hold);
}

// A renderer was destroyed with a pipeline compile still running (only while the game closes).
inline void note_compiles_left_running() { closing_detail::state().compiles_left.store(true); }
inline bool compiles_left_running() { return closing_detail::state().compiles_left.load(); }

// The host's last step: with a compile left running the process ends here (its threads keep the kept renderer until then).
inline int end_process_if_compiles_left(int code) {
    if (!compiles_left_running()) return code;
    std::cout << "SHUTDOWN done; the pipeline compile left running ends with the process\n";
    closing_detail::flush_output();
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
#endif
    return code;
}

} // namespace skate3::render
