#include "win32_window.hpp"
#include <windows.h>
#include <windowsx.h>
#include "skate3/render/game_closing.hpp"
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace skate3::viewer {
namespace {
constexpr wchar_t class_name[] = L"skate3_viewer_diagnostic";

LRESULT CALLBACK window_procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    if (auto* self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)))
        return self->handle(hwnd, message, wparam, lparam);
    return DefWindowProcW(hwnd, message, wparam, lparam);
}
} // namespace

Win32Window::Win32Window(const std::wstring& title, int client_width, int client_height, bool visible, void* parent_window) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE instance = GetModuleHandleW(nullptr);
    hinstance_ = instance;
    WNDCLASSEXW wc{sizeof(WNDCLASSEXW)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = window_procedure;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    // The exe's icon resource 1 (tools/deck_viewer/CMakeLists.txt) for the title bar and the taskbar, each at the system's size
    // (no LR_SHARED: its cache returns the first size loaded). An exe without one keeps Windows' default icon.
    wc.hIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
    wc.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    wc.lpszClassName = class_name;
    RegisterClassExW(&wc); // a repeat registration fails harmlessly
    HWND parent = static_cast<HWND>(parent_window);
    parent_window_ = parent;
    const DWORD style = parent ? (WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | (visible ? WS_VISIBLE : 0)) : WS_OVERLAPPEDWINDOW;
    RECT rect{0, 0, client_width, client_height};
    if (parent) { RECT parent_client{}; GetClientRect(parent, &parent_client); rect.right=parent_client.right; rect.bottom=parent_client.bottom; }
    else AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExW(0, class_name, title.c_str(), style, parent ? 0 : CW_USEDEFAULT, parent ? 0 : CW_USEDEFAULT,
                                rect.right - rect.left, rect.bottom - rect.top, parent, nullptr, instance, this);
    if (!hwnd) throw std::runtime_error("CreateWindowExW failed");
    if (parent) {
        const auto actual_style=GetWindowLongPtrW(hwnd,GWL_STYLE);
        if (!IsWindow(parent) || GetParent(hwnd)!=parent || GetAncestor(hwnd,GA_ROOT)!=parent || !(actual_style&WS_CHILD)) {
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
            DestroyWindow(hwnd);
            throw std::runtime_error("Embedded viewer window did not attach to the startup window");
        }
    }
    hwnd_ = hwnd;
    RECT client;
    GetClientRect(hwnd, &client);
    width_ = static_cast<std::uint32_t>(client.right - client.left);
    height_ = static_cast<std::uint32_t>(client.bottom - client.top);
    if (visible) {
        ShowWindow(hwnd, SW_SHOWNORMAL);
        UpdateWindow(hwnd);
        if (!parent) SetForegroundWindow(hwnd);
        SetFocus(hwnd);
    }
}

Win32Window::~Win32Window() {
    if (hwnd_) {
        SetWindowLongPtrW(static_cast<HWND>(hwnd_), GWLP_USERDATA, 0);
        DestroyWindow(static_cast<HWND>(hwnd_));
    }
}

bool Win32Window::pump() {
    pressed_.fill(false);
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (!open_) return false;
    if (parent_window_) {
        const auto parent=static_cast<HWND>(parent_window_);
        const auto child=static_cast<HWND>(hwnd_);
        if (!IsWindow(parent) || !IsWindow(child)) {
            open_=false;
            return false;
        }
        RECT parent_client{},own_client{};
        if (GetClientRect(parent,&parent_client) && GetClientRect(child,&own_client)) {
            const int parent_width=parent_client.right-parent_client.left;
            const int parent_height=parent_client.bottom-parent_client.top;
            if (parent_width>0 && parent_height>0 &&
                (own_client.right-own_client.left!=parent_width || own_client.bottom-own_client.top!=parent_height)) {
                SetWindowPos(child,nullptr,0,0,parent_width,parent_height,SWP_NOZORDER|SWP_NOACTIVATE);
            }
        }
    }
    return open_;
}
render::NativeWindow Win32Window::native() const { return {hinstance_, hwnd_}; }

bool Win32Window::consume_resized() {
    const bool r = resized_;
    resized_ = false;
    return r;
}

bool Win32Window::key_down(int vk) const { return vk >= 0 && vk < 256 && down_[static_cast<std::size_t>(vk)]; }
bool Win32Window::key_pressed(int vk) const { return vk >= 0 && vk < 256 && pressed_[static_cast<std::size_t>(vk)]; }

std::pair<float, float> Win32Window::consume_mouse_delta() {
    const std::pair<float, float> d{dx_, dy_};
    dx_ = dy_ = 0.f;
    return d;
}
float Win32Window::consume_wheel() {
    const float w = wheel_;
    wheel_ = 0.f;
    return w;
}
std::optional<Click> Win32Window::consume_click() {
    auto c = click_;
    click_.reset();
    return c;
}

std::wstring Win32Window::consume_text() {
    std::wstring text;
    text.swap(text_input_);
    return text;
}

void Win32Window::set_text_keys(bool enabled) {
    if (enabled == text_keys_enabled_) return;
    text_keys_.clear();
    text_keys_enabled_ = enabled;
    // The keys must reach this window (as the removed begin_text_entry did). Not for a hidden window: a test run takes no focus.
    if (enabled && hwnd_ && IsWindowVisible(static_cast<HWND>(hwnd_))) SetFocus(static_cast<HWND>(hwnd_));
}

std::vector<assets::TextKey> Win32Window::consume_text_keys() {
    std::vector<assets::TextKey> keys;
    keys.swap(text_keys_);
    return keys;
}

// An editing key of a text entry (WM_KEYDOWN, repeats included); the characters come from WM_CHAR.
void Win32Window::queue_text_key(unsigned long long vk) {
    if (!text_keys_enabled_ || text_keys_.size() >= 1024) return;
    using Kind = assets::TextKey::Kind;
    const bool shift = GetKeyState(VK_SHIFT) < 0, control = GetKeyState(VK_CONTROL) < 0, alt = GetKeyState(VK_MENU) < 0;
    std::optional<Kind> kind;
    if (control && !alt) { // not AltGr (Ctrl+Alt), which types characters
        if (vk == 'A') kind = Kind::select_all;
        else if (vk == 'C' || vk == VK_INSERT) kind = Kind::copy;
        else if (vk == 'X') kind = Kind::cut;
        else if (vk == 'V') kind = Kind::paste;
    } else if (shift && vk == VK_INSERT) kind = Kind::paste;
    else if (shift && vk == VK_DELETE) kind = Kind::cut;
    if (!kind) switch (vk) {
        case VK_BACK: kind = Kind::backspace; break;
        case VK_DELETE: kind = Kind::del; break;
        case VK_LEFT: kind = Kind::left; break;
        case VK_RIGHT: kind = Kind::right; break;
        case VK_HOME: kind = Kind::home; break;
        case VK_END: kind = Kind::end; break;
        default: return;
    }
    text_keys_.push_back({*kind, 0, shift});
}

assets::TextClipboard Win32Window::text_clipboard() {
    const auto hwnd = static_cast<HWND>(hwnd_);
    assets::TextClipboard clipboard;
    clipboard.get = [hwnd] {
        std::string text;
        if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(hwnd)) return text;
        if (const HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
            if (const auto* wide = static_cast<const wchar_t*>(GlobalLock(data))) {
                const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr); // with the terminator
                if (bytes > 1) {
                    text.resize(static_cast<std::size_t>(bytes));
                    WideCharToMultiByte(CP_UTF8, 0, wide, -1, text.data(), bytes, nullptr, nullptr);
                    text.resize(static_cast<std::size_t>(bytes) - 1);
                }
                GlobalUnlock(data);
            }
        }
        CloseClipboard();
        return text;
    };
    clipboard.set = [hwnd](const std::string& text) {
        const int length = text.empty() ? 0 : MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
        const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, (static_cast<std::size_t>(length) + 1) * sizeof(wchar_t));
        if (!memory) return;
        auto* wide = static_cast<wchar_t*>(GlobalLock(memory));
        if (!wide) { GlobalFree(memory); return; }
        if (length > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide, length);
        wide[length] = L'\0';
        GlobalUnlock(memory);
        if (!OpenClipboard(hwnd)) { GlobalFree(memory); return; }
        EmptyClipboard();
        if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory); // on success the clipboard owns the memory
        CloseClipboard();
    };
    return clipboard;
}

void Win32Window::set_title(const std::wstring& title) { SetWindowTextW(static_cast<HWND>(hwnd_), title.c_str()); }
void Win32Window::set_client_size(int width, int height) {
    RECT rect{0, 0, width, height};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    SetWindowPos(static_cast<HWND>(hwnd_), nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}
void Win32Window::minimize() { ShowWindow(static_cast<HWND>(hwnd_), SW_MINIMIZE); }
void Win32Window::restore() { ShowWindow(static_cast<HWND>(hwnd_), SW_RESTORE); }
void Win32Window::close() { closed_by_program_ = true; PostMessageW(static_cast<HWND>(hwnd_), WM_CLOSE, 0, 0); }
void Win32Window::toggle_borderless() {
    static_assert(sizeof(WINDOWPLACEMENT) <= sizeof(saved_placement_));
    if (parent_window_) return; // an embedded child follows its host window
    const auto hwnd = static_cast<HWND>(hwnd_);
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (!borderless_) {
        WINDOWPLACEMENT placement{sizeof(placement)};
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetWindowPlacement(hwnd, &placement) || !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        std::memcpy(saved_placement_.data(), &placement, sizeof(placement));
        SetWindowLongPtrW(hwnd, GWL_STYLE, (style & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW)) | WS_POPUP);
        const RECT& r = monitor.rcMonitor;
        SetWindowPos(hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        borderless_ = true;
    } else {
        SetWindowLongPtrW(hwnd, GWL_STYLE, (style & ~static_cast<LONG_PTR>(WS_POPUP)) | WS_OVERLAPPEDWINDOW);
        WINDOWPLACEMENT placement{};
        std::memcpy(&placement, saved_placement_.data(), sizeof(placement));
        SetWindowPlacement(hwnd, &placement);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        borderless_ = false;
    }
}

long long Win32Window::handle(void* window, unsigned message, unsigned long long wparam, long long lparam) {
    // hwnd_ is not yet set for messages sent during CreateWindowExW.
    HWND hwnd = static_cast<HWND>(window);
    switch (message) {
    case WM_CLOSE:
        open_ = false;
        // ==== closing ==== (render/game_closing.hpp) the player's close ends the game: the window goes at once and the game saves
        // and shuts down behind it, so a slow teardown never shows a window that stopped answering (user 2026-12-01: "the game
        // when closing just freezes"); the watchdog ends anything that still holds the process. The game's own close (close():
        // the end of a --frames run, a finished Cosmetic Builder run, a rendered demo) keeps its window until the run ends and arms
        // no watchdog (a video may still be finishing).
        if (!closed_by_program_) ShowWindow(hwnd, SW_HIDE);
        render::game_closing_requested(!closed_by_program_);
        return 0;
    case WM_SIZE:
        minimized_ = wparam == SIZE_MINIMIZED;
        width_ = LOWORD(lparam);
        height_ = HIWORD(lparam);
        resized_ = true;
        return 0;
    case WM_KILLFOCUS:
        down_.fill(false);
        text_input_.clear();
        text_keys_.clear();
        right_button_ = false;
        ReleaseCapture();
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (message == WM_SYSKEYDOWN && wparam == VK_RETURN && (lparam & (1ll << 29))) { // Alt+Enter (not seen as Enter)
            if (!(lparam & (1ll << 30))) toggle_borderless(); // first press, not auto-repeat
            return 0;
        }
        if (wparam < 256) {
            if (!down_[wparam]) pressed_[wparam] = true;
            down_[wparam] = true;
        }
        if (message == WM_SYSKEYDOWN) break; // keep Alt+F4 working
        queue_text_key(wparam); // every WM_KEYDOWN, the auto-repeat ones too
        return 0;
    case WM_SYSCHAR:
        if (wparam == VK_RETURN) return 0; // Alt+Enter: no menu beep
        break;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (wparam < 256) down_[wparam] = false;
        if (message == WM_SYSKEYUP) break;
        return 0;
    case WM_CHAR:
        if (text_keys_enabled_) { // a text entry is up: the character goes to its queue (ASCII: the names and codes are byte strings)
            if (wparam >= 0x20 && wparam < 0x7f && text_keys_.size() < 1024)
                text_keys_.push_back({assets::TextKey::Kind::character, static_cast<char>(wparam), false});
            return 0;
        }
        if (wparam >= 0x20 && wparam != 0x7f && text_input_.size() < 1024)
            text_input_.push_back(static_cast<wchar_t>(wparam));
        return 0;
    case WM_UNICHAR:
        if (wparam == UNICODE_NOCHAR) return TRUE;
        if (wparam >= 0x20 && wparam <= 0x10ffff && wparam != 0x7f && text_input_.size() < 1023) {
            if (wparam <= 0xffff) {
                text_input_.push_back(static_cast<wchar_t>(wparam));
            } else {
                const auto codepoint = static_cast<unsigned>(wparam) - 0x10000u;
                text_input_.push_back(static_cast<wchar_t>(0xd800u + (codepoint >> 10)));
                text_input_.push_back(static_cast<wchar_t>(0xdc00u + (codepoint & 0x3ffu)));
            }
        }
        return 0;
    case WM_RBUTTONDOWN:
        right_button_ = true;
        last_x_ = GET_X_LPARAM(lparam);
        last_y_ = GET_Y_LPARAM(lparam);
        SetCapture(hwnd);
        return 0;
    case WM_RBUTTONUP:
        right_button_ = false;
        ReleaseCapture();
        return 0;
    case WM_LBUTTONDOWN:
        click_ = Click{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        return 0;
    case WM_MOUSEMOVE:
        if (right_button_) {
            const int x = GET_X_LPARAM(lparam), y = GET_Y_LPARAM(lparam);
            dx_ += static_cast<float>(x - last_x_);
            dy_ += static_cast<float>(y - last_y_);
            last_x_ = x;
            last_y_ = y;
        }
        return 0;
    case WM_MOUSEWHEEL:
        wheel_ += static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, message, static_cast<WPARAM>(wparam), static_cast<LPARAM>(lparam));
}

} // namespace skate3::viewer
