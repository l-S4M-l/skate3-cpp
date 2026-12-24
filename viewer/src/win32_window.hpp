#pragma once
#include "skate3/assets/text_edit.hpp"
#include "skate3/render/vk_renderer.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Minimal Win32 event capture for viewer hosts. Character input is queued as UTF-16.
namespace skate3::viewer {

struct Click { int x{}, y{}; };

class Win32Window {
public:
    // visible = false creates the window without showing it (no taskbar entry, no focus change).
    Win32Window(const std::wstring& title, int client_width, int client_height, bool visible = true, void* parent_window = nullptr);
    ~Win32Window();
    Win32Window(const Win32Window&) = delete;
    Win32Window& operator=(const Win32Window&) = delete;

    // Processes pending messages; returns false once the window was closed.
    bool pump();
    render::NativeWindow native() const;
    std::uint32_t width() const { return width_; }
    std::uint32_t height() const { return height_; }
    bool minimized() const { return minimized_; }
    bool consume_resized();

    bool key_down(int virtual_key) const;
    bool key_pressed(int virtual_key) const; // went down since the previous pump()
    std::wstring consume_text(); // queued WM_CHAR/WM_UNICHAR input since the previous consume
    // Text entry (assets::TextEdit, the editor behind every typed entry): while enabled, the typed characters and the editing
    // keys (Backspace, Delete, Left, Right, Home, End, Ctrl+A / C / X / V) are queued in the order typed, with the system's key
    // repeat (WM_CHAR and every WM_KEYDOWN, so a held key repeats at the user's Windows rate). Enabling starts from an empty
    // queue, so the key that opened the entry is not typed into it.
    void set_text_keys(bool enabled);
    std::vector<assets::TextKey> consume_text_keys();
    assets::TextClipboard text_clipboard(); // the system clipboard's text, for TextEdit::apply (valid while this window lives)
    bool look_active() const { return right_button_; }
    std::pair<float, float> consume_mouse_delta();
    float consume_wheel();
    std::optional<Click> consume_click();

    void set_title(const std::wstring&);
    void set_client_size(int width, int height);
    void minimize();
    void restore();
    void close();
    // Alt+Enter: a borderless window covering its monitor, and back to the saved window (not for embedded child windows).
    void toggle_borderless();
    bool borderless() const { return borderless_; }

    // Called by the window procedure (WPARAM/LPARAM/LRESULT on x64).
    long long handle(void* hwnd, unsigned message, unsigned long long wparam, long long lparam);

private:
    void queue_text_key(unsigned long long virtual_key);
    void* hinstance_{};
    void* hwnd_{};
    void* parent_window_{};
    std::vector<assets::TextKey> text_keys_;
    bool text_keys_enabled_ = false;
    std::uint32_t width_{}, height_{};
    bool open_ = true, resized_ = false, minimized_ = false, right_button_ = false, borderless_ = false;
    bool closed_by_program_ = false; // ==== closing ==== close() posted the WM_CLOSE (not the player)
    std::array<std::uint8_t, 64> saved_placement_{}; // WINDOWPLACEMENT before going borderless
    std::array<bool, 256> down_{}, pressed_{};
    std::wstring text_input_;
    int last_x_{}, last_y_{};
    float dx_{}, dy_{}, wheel_{};
    std::optional<Click> click_;
};

} // namespace skate3::viewer
