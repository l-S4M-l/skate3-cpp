#pragma once
// ==== winmm joysticks ==== (2026-12-05) RPCS3's MMJoystick handler reads joysticks through winmm, which calls the joystick driver,
// and a bad driver can fault inside the call: a tester's launcher died at start-up with "access violation writing
// 0x0000000000000000" in joyGetPosEx. The game calls the same functions (Manager::devices: F8 and the automatic draft; a player on
// the MMJoystick handler every read), and a fault there would end the game. Each call here runs under SEH; the first fault switches
// winmm joysticks off for the rest of the run (they answer JOYERR_UNPLUGGED / 0 devices, one PAD line says so), so the keyboard,
// XInput and PlayStation pads keep working. SKATE3_TEST_WINMM_FAULT=1 faults inside the guard on purpose (pad_input_tests).
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN // as pad_manager.cpp: no RPC headers (rpcndr.h's `small` macro breaks code that names a variable small)
#endif
#include <windows.h>
#include <mmsystem.h>

#include <atomic>
#include <cstdlib>
#include <iostream>

namespace skate3::input::pad::winmm_guard {

inline std::atomic<bool>& faulted() {
    static std::atomic<bool> value{false};
    return value;
}

inline bool test_fault() {
    static const bool on = [] {
        char* value = nullptr;
        std::size_t size = 0;
        const bool set = _dupenv_s(&value, &size, "SKATE3_TEST_WINMM_FAULT") == 0 && value && value[0] == '1';
        std::free(value);
        return set;
    }();
    return on;
}

namespace detail {
// A fault in the driver: the access violations (and an in-page error); anything else goes on as before.
inline int filter(unsigned long code) {
    return code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}
// SEH only: these hold no C++ objects to unwind.
inline MMRESULT pos_ex(UINT id, JOYINFOEX* info, bool fault, bool* faulted) noexcept {
    __try {
        if (fault) {
            volatile int* volatile null_pointer = nullptr;
            *null_pointer = 0; // the tester's fault: a write through a null pointer inside the call
        }
        return joyGetPosEx(id, info);
    } __except (filter(GetExceptionCode())) {
        *faulted = true;
        return JOYERR_UNPLUGGED;
    }
}
inline MMRESULT dev_caps(UINT id, JOYCAPSW* caps, bool* faulted) noexcept {
    __try {
        return joyGetDevCapsW(id, caps, sizeof(*caps));
    } __except (filter(GetExceptionCode())) {
        *faulted = true;
        return JOYERR_UNPLUGGED;
    }
}
inline UINT num_devs(bool* faulted) noexcept {
    __try {
        return joyGetNumDevs();
    } __except (filter(GetExceptionCode())) {
        *faulted = true;
        return 0;
    }
}
} // namespace detail

inline void note(bool now) {
    if (now && !faulted().exchange(true))
        std::cout << "PAD winmm joysticks switched off for this run: the joystick driver faulted inside winmm (access violation)\n";
}

inline MMRESULT joy_get_pos_ex(UINT id, JOYINFOEX* info) {
    if (faulted()) return JOYERR_UNPLUGGED;
    bool fault = false;
    const MMRESULT result = detail::pos_ex(id, info, test_fault(), &fault);
    note(fault);
    return result;
}

inline MMRESULT joy_get_dev_caps(UINT id, JOYCAPSW* caps) {
    if (faulted()) return JOYERR_UNPLUGGED;
    bool fault = false;
    const MMRESULT result = detail::dev_caps(id, caps, &fault);
    note(fault);
    return result;
}

inline UINT joy_get_num_devs() {
    if (faulted()) return 0;
    bool fault = false;
    const UINT count = detail::num_devs(&fault);
    note(fault);
    return count;
}

} // namespace skate3::input::pad::winmm_guard
#endif
