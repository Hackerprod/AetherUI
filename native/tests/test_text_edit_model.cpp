// TEXT-EDIT P1: the editing state transformer (apply_edit): key rows of editing_behavior.cc:94-181, insertion at the caret, replace-on-type,
// range deletion without narrowing, maxlength by UTF-16 units and the single-line text filter. Chrome 159 measurements are named per row
// (work/TEXT-EDIT/validation.md section 2.3 and the CDP probes of native/scripts/gen_text_edit_golden.mjs).
#include "../src/editing/text_edit.h"

#include <cstdio>
#include <string>

using namespace aether::editing;

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }

static std::u16string apply_splice(std::u16string_view value, const edit_result& r) {
    std::u16string out(value.substr(0, r.replace_start));
    out += r.replacement;
    out += value.substr(r.replace_end);
    return out;
}
static edit_result type(std::u16string_view value, selection_range sel, std::u16string_view text, std::int64_t max = -1) {
    edit_command c; c.kind = edit_command_kind::insert_text; c.text = text;
    edit_options o; o.max_length = max;
    return apply_edit(c, value, sel, o);
}
static edit_result press(std::u16string_view value, selection_range sel, edit_key k, std::uint32_t mods = 0) {
    edit_command c; c.kind = edit_command_kind::key_down; c.key = k; c.modifiers = mods;
    return apply_edit(c, value, sel, {});
}

static void insertion() {
    // "abcd", Left, Left, "X" -> "abXcd", caret after X (the P1 done criterion).
    std::u16string v = u"abcd";
    selection_range sel{4, 4};
    for (int i = 0; i < 2; ++i) sel = press(v, sel, edit_key::left).selection;
    expect(sel.focus == 2, "two lefts from the end land at 2");
    const auto r = type(v, sel, u"X");
    expect(r.consumed && r.value_changed && apply_splice(v, r) == u"abXcd" && r.selection.anchor == 3 && r.selection.focus == 3 && r.type == input_type::insert_text, "insert at the caret");
    // A whole surrogate pair at once (WM_CHAR halves are paired by the host) and a caret after it.
    const auto pair = type(u"ab", {1, 1}, std::u16string{char16_t(0xD83D), char16_t(0xDE00)});
    expect(apply_splice(u"ab", pair) == std::u16string{u'a', char16_t(0xD83D), char16_t(0xDE00), u'b'} && pair.selection.focus == 3, "surrogate pair inserted whole");
    // Typing replaces a range (typing_command.cc:419-466 replaces the selection).
    const auto replace = type(u"hello", {1, 4}, u"E");
    expect(apply_splice(u"hello", replace) == u"hEo" && replace.selection.focus == 2, "replace-on-type");
    // Empty filtered text with a caret does nothing (typing_command.cc:464-465), with a range it deletes the range.
    const auto nothing = type(u"abc", {1, 1}, u"\n");
    expect(nothing.consumed && !nothing.value_changed, "a lone newline into a caret is a no-op");
    const auto kill = type(u"abc", {0, 2}, u"\r\n");
    expect(kill.value_changed && apply_splice(u"abc", kill) == u"c", "an empty insertion over a range deletes it");
    // Offsets beyond the value are clamped, a stale selection never throws.
    const auto clamped = type(u"ab", {9, 9}, u"c");
    expect(apply_splice(u"ab", clamped) == u"abc", "clamped selection");
}

static void movement() {
    expect(press(u"abc", {2, 2}, edit_key::left).selection.focus == 1, "Left");
    expect(press(u"abc", {0, 0}, edit_key::left).selection.focus == 0, "Left at start stays");
    expect(press(u"abc", {3, 3}, edit_key::right).selection.focus == 3, "Right at end stays");
    expect(press(u"abc", {1, 1}, edit_key::home).selection.focus == 0 && press(u"abc", {1, 1}, edit_key::end).selection.focus == 3, "Home / End");
    expect(press(u"abc", {1, 1}, edit_key::home, kModCtrl).selection.focus == 0 && press(u"abc", {1, 1}, edit_key::end, kModCtrl).selection.focus == 3, "Ctrl+Home / Ctrl+End");
    // selection_modifier.cc:793-795 / :561-562: a range collapses to its start (Left) / end (Right), whatever the direction.
    expect(press(u"abcdef", {4, 1}, edit_key::left).selection.focus == 1 && press(u"abcdef", {1, 4}, edit_key::left).selection.anchor == 1, "Left collapses to start");
    expect(press(u"abcdef", {4, 1}, edit_key::right).selection.focus == 4 && press(u"abcdef", {1, 4}, edit_key::right).selection.anchor == 4, "Right collapses to end");
    // Modifier combinations of other editing commands are not handled by P1 (Shift = extend, Ctrl = word, Alt = system key).
    expect(!press(u"abc", {1, 1}, edit_key::left, kModShift).consumed && !press(u"abc", {1, 1}, edit_key::right, kModCtrl).consumed &&
           !press(u"abc", {1, 1}, edit_key::home, kModAlt).consumed && !press(u"abc", {1, 1}, edit_key::delete_forward, kModShift).consumed &&
           !press(u"abc", {1, 1}, edit_key::backspace, kModCtrl).consumed, "unhandled modifier rows");
    // {VKEY_BACK, kShiftKey, DeleteBackward} is a table row.
    expect(press(u"abc", {2, 2}, edit_key::backspace, kModShift).value_changed, "Shift+Backspace deletes backward");
}

static void deletion() {
    // typing_command.cc:976-980: an existing range is deleted as is; the backspace narrowing (:957-958) is for a caret extended by plain Backspace.
    const std::u16string e_acute = u"é";
    const auto range = press(e_acute, {0, 2}, edit_key::backspace);
    expect(range.value_changed && range.replace_start == 0 && range.replace_end == 2, "a selected grapheme is deleted whole by Backspace");
    const auto caret = press(e_acute, {2, 2}, edit_key::backspace);
    expect(caret.replace_start == 1 && caret.replace_end == 2, "caret Backspace removes only the combining mark (Chrome 159)");
    expect(press(e_acute, {0, 0}, edit_key::delete_forward).replace_end == 2, "Delete removes the grapheme (Chrome 159)");
    expect(press(u"abc", {0, 0}, edit_key::backspace).consumed && !press(u"abc", {0, 0}, edit_key::backspace).value_changed, "Backspace at start is consumed, no change");
    expect(press(u"abc", {3, 3}, edit_key::delete_forward).consumed && !press(u"abc", {3, 3}, edit_key::delete_forward).value_changed, "Delete at end is consumed, no change");
    const auto fwd = press(u"abcdef", {4, 1}, edit_key::delete_forward);
    expect(fwd.replace_start == 1 && fwd.replace_end == 4 && fwd.type == input_type::delete_content_forward && fwd.selection.focus == 1, "Delete over a range, direction independent");
    // A surrogate pair is never split by Backspace or Delete (the old host removed one UTF-16 unit).
    const std::u16string smile{u'a', char16_t(0xD83D), char16_t(0xDE00)};
    const auto bs = press(smile, {3, 3}, edit_key::backspace);
    expect(bs.replace_start == 1 && bs.replace_end == 3, "Backspace removes the pair");
    const std::u16string smile_first{char16_t(0xD83D), char16_t(0xDE00), u'b'};
    expect(press(smile_first, {0, 0}, edit_key::delete_forward).replace_end == 2, "Delete removes the pair");
}

// text_field_input_type.cc:649-738 against the Chrome 159 clipboard probes of validation.md section 2.3 (paste uses the same filter).
static std::u16string filtered(const char16_t* text, std::size_t old_length = 0, std::size_t selection = 0, std::int64_t max = -1) {
    return filter_before_text_inserted(text, old_length, selection, max);
}
static void text_filter() {
    expect(filtered(u"a\r\nb\n\n") == u"a b", "trailing breaks stripped, CRLF -> one space");
    expect(filtered(u"\n\n").empty() && filtered(u"\r").empty(), "only line breaks -> empty");
    expect(filtered(u"a\nb") == u"a b" && filtered(u"a\rb") == u"a b", "LF / CR -> space");
    expect(filtered(u"\nabc") == u" abc", "a leading break becomes a space (only trailing ones are stripped)");
    expect(filtered(u"abc\n\nd\n") == u"abc  d", "two inner breaks -> two spaces");
    expect(filtered(u"a b\u0085c") == u"a b\u0085c" && filtered(u"a\tb") == u"a\tb", "only CR / LF are filtered");
    const std::u16string x_smile_y{u'x', char16_t(0xD83D), char16_t(0xDE00), u'y'};
    expect(filter_before_text_inserted(x_smile_y, 0, 0, 2) == u"x", "maxlength 2 never leaves a lone lead surrogate");
    const std::u16string ab_smile{u'a', u'b', char16_t(0xD83D), char16_t(0xDE00)};
    expect(filter_before_text_inserted(ab_smile, 0, 0, 3) == u"ab", "maxlength 3 drops the whole pair");
    expect(filter_before_text_inserted(u"abcdef", 2, 1, 4) == u"abc", "the limit counts the selection being replaced: 1 + 3 = 4 -> '1abc'");
    // Typing at the limit.
    const auto at_limit = type(u"abcd", {4, 4}, u"e", 4);
    expect(at_limit.consumed && !at_limit.value_changed, "typing at maxlength is consumed, no change");
    const auto replace_at_limit = type(u"abcd", {1, 2}, u"X", 4);
    expect(apply_splice(u"abcd", replace_at_limit) == u"aXcd", "typing over a selection at maxlength replaces");
    const std::u16string emoji{char16_t(0xD83D), char16_t(0xDE00)};
    const auto pair_over_limit = type(u"abc", {3, 3}, emoji, 4);
    expect(!pair_over_limit.value_changed, "a surrogate pair does not fit into the last unit");
}

static void conversions() {
    expect(utf16_to_utf8(u"aé€") == "a\xC3\xA9\xE2\x82\xAC", "BMP to UTF-8");
    expect(utf16_to_utf8(std::u16string{char16_t(0xD83D), char16_t(0xDE00)}) == "\xF0\x9F\x98\x80", "pair to UTF-8");
    expect(utf16_to_utf8(std::u16string{u'a', char16_t(0xD83D), u'b'}) == "a\xEF\xBF\xBD" "b", "lone lead surrogate -> U+FFFD");
    expect(utf8_to_utf16("a\xC3\xA9\xF0\x9F\x98\x80") == std::u16string{u'a', u'é', char16_t(0xD83D), char16_t(0xDE00)}, "UTF-8 to UTF-16");
    expect(utf8_to_utf16("a\xFF" "b") == std::u16string{u'a', char16_t(0xFFFD), u'b'}, "malformed byte -> U+FFFD");
    const std::u16string v{u'a', char16_t(0xD83D), char16_t(0xDE00), u'é', u'b'};
    expect(utf8_offset_of_utf16(v, 0) == 0 && utf8_offset_of_utf16(v, 1) == 1 && utf8_offset_of_utf16(v, 2) == 1 && utf8_offset_of_utf16(v, 3) == 5 &&
           utf8_offset_of_utf16(v, 4) == 7 && utf8_offset_of_utf16(v, 5) == 8 && utf8_offset_of_utf16(v, 99) == 8, "UTF-16 -> UTF-8 offsets (inside a pair rounds down)");
}

int main() {
    insertion();
    movement();
    deletion();
    text_filter();
    conversions();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("text_edit_model OK");
    return 0;
}
