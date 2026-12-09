#include "text_edit.h"

#include "text_segmentation.h"

#include <algorithm>

namespace aether::editing {
namespace {

bool is_lead(char16_t u) { return (u & 0xFC00) == 0xD800; }
bool is_trail(char16_t u) { return (u & 0xFC00) == 0xDC00; }
bool is_ascii_line_break(char16_t c) { return c == u'\n' || c == u'\r'; }

std::size_t clamp_offset(std::size_t offset, std::size_t length) { return std::min(offset, length); }

// Replaces `from` by `to` everywhere (WTF String::Replace(const char*, const char*)).
void replace_all(std::u16string& text, std::u16string_view from, std::u16string_view to) {
    std::size_t at = 0;
    while ((at = text.find(from, at)) != std::u16string::npos) {
        text.replace(at, from.size(), to);
        at += to.size();
    }
}

} // namespace

std::u16string_view limit_length(std::u16string_view text, std::size_t max_length) {
    std::size_t new_length = std::min(max_length, text.size());
    if (new_length == text.size()) return text;
    if (new_length > 0 && is_lead(text[new_length - 1])) --new_length;   // never leaves a lone lead surrogate
    return text.substr(0, new_length);
}

std::u16string filter_before_text_inserted(std::u16string_view text, std::size_t old_length, std::size_t selection_length, std::int64_t max_length) {
    // Selected characters will be removed by the next text event.
    const std::size_t base_length = old_length >= selection_length ? old_length - selection_length : 0;
    const std::size_t max_len = max_length < 0 ? 0x7FFFFFFFu : static_cast<std::size_t>(max_length);
    const std::size_t appendable_length = max_len > base_length ? max_len - base_length : 0;

    // Trailing line breaks are dropped first (:724-728), then CRLF / CR / LF become a space (:729-731), then the limit (:733).
    std::size_t text_length = text.size();
    while (text_length > 0 && is_ascii_line_break(text[text_length - 1])) --text_length;
    std::u16string result(text.substr(0, text_length));
    replace_all(result, u"\r\n", u" ");
    replace_all(result, u"\r", u" ");
    replace_all(result, u"\n", u" ");
    return std::u16string(limit_length(result, appendable_length));
}

edit_result apply_edit(const edit_command& command, std::u16string_view value, selection_range selection, const edit_options& options) {
    edit_result result;
    const std::size_t length = value.size();
    selection.anchor = clamp_offset(selection.anchor, length);
    selection.focus = clamp_offset(selection.focus, length);
    result.selection = selection;
    result.replace_start = result.replace_end = selection.start();

    auto move_caret = [&](std::size_t to) {
        result.consumed = true;
        result.selection = {to, to};
        result.selection_changed = to != selection.anchor || to != selection.focus;
    };
    auto splice = [&](std::size_t start, std::size_t end, std::u16string replacement, std::size_t caret, input_type type) {
        result.consumed = true;
        result.value_changed = true;
        result.type = type;
        result.replace_start = start;
        result.replace_end = end;
        result.replacement = std::move(replacement);
        result.selection = {caret, caret};
        result.selection_changed = true;
    };

    switch (command.kind) {
    case edit_command_kind::set_selection: {
        const selection_range next{clamp_offset(command.anchor, length), clamp_offset(command.focus, length)};
        result.consumed = true;
        result.selection = next;
        result.selection_changed = next.anchor != selection.anchor || next.focus != selection.focus;
        return result;
    }
    case edit_command_kind::insert_text: {
        // typing_command.cc:442 FilterBeforeTextInserted, :464-465 nothing to do for a caret and an empty text.
        const std::size_t selection_length = selection.end() - selection.start();
        const std::u16string filtered = filter_before_text_inserted(command.text, length, selection_length, options.max_length);
        if (selection.collapsed() && filtered.empty()) {
            result.consumed = true;
            return result;
        }
        const std::size_t caret = selection.start() + filtered.size();
        splice(selection.start(), selection.end(), filtered, caret, input_type::insert_text);
        return result;
    }
    case edit_command_kind::key_down:
        break;
    }

    // editing_behavior.cc:94-181: the table is matched on the exact modifier set (Windows build).
    const std::uint32_t mods = command.modifiers & (kModShift | kModCtrl | kModAlt | kModMeta);
    switch (command.key) {
    case edit_key::left:
    case edit_key::right: {
        if (mods != 0) return result;   // Shift = ModifySelection (P2a), Ctrl = word (P2b): not handled in P1
        if (!selection.collapsed()) {   // selection_modifier.cc:793-795 / :561-562 (LTR)
            move_caret(command.key == edit_key::left ? selection.start() : selection.end());
            return result;
        }
        const std::size_t caret = selection.focus;
        std::size_t to = caret;
        if (command.key == edit_key::left) {
            if (caret > 0) to = previous_grapheme_boundary_of(value, caret);
        } else if (caret < length) {
            to = std::min(next_grapheme_boundary_of(value, caret), length);
        }
        move_caret(to);
        return result;
    }
    case edit_key::home:
    case edit_key::end: {
        // Home / End: line boundary; Ctrl+Home / Ctrl+End: document boundary (non-Mac rows). A single-line control has one line.
        if (mods != 0 && mods != kModCtrl) return result;
        move_caret(command.key == edit_key::home ? 0 : length);
        return result;
    }
    case edit_key::backspace: {
        if (mods != 0 && mods != kModShift) return result;   // {VKEY_BACK, 0 / kShiftKey, DeleteBackward}; Ctrl = word (P2b)
        if (!selection.collapsed()) {   // typing_command.cc:976-980: an existing range is deleted as is, no narrowing
            splice(selection.start(), selection.end(), {}, selection.start(), input_type::delete_content_backward);
            return result;
        }
        const std::size_t caret = selection.focus;
        if (caret == 0) {
            result.consumed = true;
            return result;
        }
        // typing_command.cc:996-998: extend backward by one grapheme, then :1079-1084 / :957-958 NarrowSelectionToBackwardDeletionUnit
        // (editing_utilities.cc:852-873: only when the extended range is longer than one code unit).
        std::size_t start = previous_grapheme_boundary_of(value, caret);
        if (caret - start > 1) start = previous_backward_deletion_offset_of(value, caret);
        splice(start, caret, {}, start, input_type::delete_content_backward);
        return result;
    }
    case edit_key::delete_forward: {
        if (mods != 0) return result;   // Shift+Delete = Cut (P3), Ctrl+Delete = word (P2b)
        if (!selection.collapsed()) {
            splice(selection.start(), selection.end(), {}, selection.start(), input_type::delete_content_forward);
            return result;
        }
        const std::size_t caret = selection.focus;
        if (caret >= length) {
            result.consumed = true;
            return result;
        }
        // typing_command.cc:1161-1259: extend forward by one grapheme and delete it, no narrowing.
        const std::size_t end = std::min(next_grapheme_boundary_of(value, caret), length);
        splice(caret, end, {}, caret, input_type::delete_content_forward);
        return result;
    }
    case edit_key::none:
        break;
    }
    return result;
}

// ------------------------------------------------------------------------------------------------ UTF-16 <-> UTF-8
std::string utf16_to_utf8(std::u16string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        char32_t cp = text[i];
        if (is_lead(text[i]) && i + 1 < text.size() && is_trail(text[i + 1])) {
            cp = 0x10000 + ((char32_t(text[i]) - 0xD800) << 10) + (char32_t(text[i + 1]) - 0xDC00);
            ++i;
        } else if (is_lead(text[i]) || is_trail(text[i])) {
            cp = 0xFFFD;   // lone surrogate (not representable in UTF-8)
        }
        if (cp < 0x80) out.push_back(static_cast<char>(cp));
        else if (cp < 0x800) { out.push_back(static_cast<char>(0xC0 | (cp >> 6))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
        else if (cp < 0x10000) { out.push_back(static_cast<char>(0xE0 | (cp >> 12))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
        else { out.push_back(static_cast<char>(0xF0 | (cp >> 18))); out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
    }
    return out;
}

std::u16string utf8_to_utf16(std::string_view text) {
    std::u16string out;
    out.reserve(text.size());
    const auto* p = reinterpret_cast<const unsigned char*>(text.data());
    const std::size_t n = text.size();
    for (std::size_t i = 0; i < n;) {
        const unsigned char b = p[i];
        std::size_t len = 0;
        char32_t cp = 0xFFFD;
        if (b < 0x80) { cp = b; len = 1; }
        else if (b >= 0xC2 && b <= 0xDF && i + 1 < n && (p[i + 1] & 0xC0) == 0x80) { cp = ((b & 0x1F) << 6) | (p[i + 1] & 0x3F); len = 2; }
        else if (b >= 0xE0 && b <= 0xEF && i + 2 < n && (p[i + 1] & 0xC0) == 0x80 && (p[i + 2] & 0xC0) == 0x80) {
            const char32_t v = ((b & 0x0F) << 12) | ((p[i + 1] & 0x3F) << 6) | (p[i + 2] & 0x3F);
            if (v >= 0x800 && !(v >= 0xD800 && v <= 0xDFFF)) { cp = v; len = 3; }
        } else if (b >= 0xF0 && b <= 0xF4 && i + 3 < n && (p[i + 1] & 0xC0) == 0x80 && (p[i + 2] & 0xC0) == 0x80 && (p[i + 3] & 0xC0) == 0x80) {
            const char32_t v = ((b & 0x07) << 18) | ((p[i + 1] & 0x3F) << 12) | ((p[i + 2] & 0x3F) << 6) | (p[i + 3] & 0x3F);
            if (v >= 0x10000 && v <= 0x10FFFF) { cp = v; len = 4; }
        }
        if (len == 0) { cp = 0xFFFD; len = 1; }
        i += len;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
        } else {
            out.push_back(static_cast<char16_t>(cp));
        }
    }
    return out;
}

std::size_t utf8_offset_of_utf16(std::u16string_view value, std::size_t offset16) {
    std::size_t bytes = 0;
    const std::size_t limit = std::min(offset16, value.size());
    for (std::size_t i = 0; i < limit;) {
        const char16_t u = value[i];
        if (is_lead(u) && i + 1 < value.size() && is_trail(value[i + 1])) {
            if (i + 2 > limit) break;   // offset inside the pair: round down to the pair start
            bytes += 4;
            i += 2;
        } else {
            bytes += u < 0x80 ? 1 : (u < 0x800 ? 2 : 3);   // a lone surrogate encodes as U+FFFD (3 bytes)
            ++i;
        }
    }
    return bytes;
}

} // namespace aether::editing
