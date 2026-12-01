// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// One line of typed text with a caret and a selection: the editing behind every typed entry of the port (the cheat code, a
// park's name, the team / teammate names, the new career's names). HOST: TU3 pushes the keyboard state 46, which shows the
// console's keyboard and leaves the editing to it; this is what a PC keyboard gets instead. The host queues the keys with the
// system's key repeat (viewer Win32Window::consume_text_keys) and feeds them to apply(); the owner shows display().
// New typed entries use this through assets::TextEntryPopup (pause_submenus.hpp), not their own key handling.
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace skate3::assets {

// A typed key, in the order typed.
struct TextKey {
    enum class Kind : std::uint8_t { character, backspace, del, left, right, home, end, select_all, copy, cut, paste };
    Kind kind = Kind::character;
    char character = 0; // Kind::character
    bool shift = false; // left / right / home / end: the selection grows from where it started
};

// Where copy / cut put the selection and what paste reads (the host's clipboard). An unset half does nothing.
struct TextClipboard {
    std::function<std::string()> get;
    std::function<void(const std::string&)> set;
};

class TextEdit {
public:
    std::size_t max_length = 16;
    std::string valid_characters; // the characters taken; empty = letters, digits and space

    const std::string& text() const { return text_; }
    std::size_t caret() const { return caret_; }
    bool has_selection() const { return anchor_ != caret_; }
    std::size_t selection_begin() const { return std::min(anchor_, caret_); }
    std::size_t selection_end() const { return std::max(anchor_, caret_); }
    std::string selected() const { return text_.substr(selection_begin(), selection_end() - selection_begin()); }

    // The text to start from, as given (cut to max_length): the caret after it, nothing selected.
    void set(std::string_view text) {
        text_.assign(text.substr(0, max_length));
        caret_ = anchor_ = text_.size();
    }
    // Printable ASCII only (the names and codes are byte strings), then the owner's set.
    bool accepts(char c) const {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u > 0x7e) return false;
        return valid_characters.empty() ? std::isalnum(u) || c == ' ' : valid_characters.find(c) != std::string::npos;
    }
    // Every function below returns whether the text, the caret or the selection changed.
    bool type(char c) { return accepts(c) && insert_accepted(std::string_view(&c, 1)); }
    // A paste: the accepted characters of `text` (so a line break or an odd character is dropped), as many as fit.
    bool insert(std::string_view text) {
        std::string taken;
        for (const char c : text)
            if (accepts(c)) taken += c;
        return insert_accepted(taken);
    }
    bool backspace() {
        if (has_selection()) return erase_selection();
        if (caret_ == 0) return false;
        text_.erase(--caret_, 1);
        anchor_ = caret_;
        return true;
    }
    bool del() {
        if (has_selection()) return erase_selection();
        if (caret_ >= text_.size()) return false;
        text_.erase(caret_, 1);
        return true;
    }
    bool move_to(std::size_t position, bool select) {
        position = std::min(position, text_.size());
        const bool changed = position != caret_ || (!select && anchor_ != position);
        caret_ = position;
        if (!select) anchor_ = position;
        return changed;
    }
    bool select_all() {
        const bool changed = anchor_ != 0 || caret_ != text_.size();
        anchor_ = 0;
        caret_ = text_.size();
        return changed;
    }
    bool apply(const TextKey& key, const TextClipboard& clipboard = {}) {
        using K = TextKey::Kind;
        switch (key.kind) {
        case K::character: return type(key.character);
        case K::backspace: return backspace();
        case K::del: return del();
        // An arrow without Shift leaves a selection at its near end, as an edit box does.
        case K::left: return move_to(!key.shift && has_selection() ? selection_begin() : caret_ - (caret_ > 0 ? 1 : 0), key.shift);
        case K::right: return move_to(!key.shift && has_selection() ? selection_end() : caret_ + 1, key.shift);
        case K::home: return move_to(0, key.shift);
        case K::end: return move_to(text_.size(), key.shift);
        case K::select_all: return select_all();
        case K::copy:
        case K::cut:
            if (!has_selection()) return false; // nothing selected: nothing copied
            if (clipboard.set) clipboard.set(selected());
            return key.kind == K::cut && erase_selection();
        case K::paste: return clipboard.get && insert(clipboard.get());
        }
        return false;
    }
    // The text as shown: the caret as '|' where the next character goes, or the selection between '[' and ']' (none of the
    // three is a character the game's keyboard accepts, so they cannot be mistaken for typed text).
    std::string display() const {
        std::string shown = text_;
        if (has_selection()) {
            shown.insert(selection_end(), 1, ']');
            shown.insert(selection_begin(), 1, '[');
        } else {
            shown.insert(caret_, 1, '|');
        }
        return shown;
    }

private:
    bool erase_selection() {
        const std::size_t begin = selection_begin();
        text_.erase(begin, selection_end() - begin);
        caret_ = anchor_ = begin;
        return true;
    }
    bool insert_accepted(std::string_view taken) {
        if (taken.empty()) return false;
        const std::size_t kept = text_.size() - (selection_end() - selection_begin());
        if (kept >= max_length) return false; // full, and nothing selected to replace
        if (has_selection()) erase_selection();
        taken = taken.substr(0, max_length - text_.size());
        text_.insert(caret_, taken);
        caret_ = anchor_ = caret_ + taken.size();
        return true;
    }

    std::string text_;
    std::size_t caret_ = 0, anchor_ = 0; // the selection is between the two
};

} // namespace skate3::assets
