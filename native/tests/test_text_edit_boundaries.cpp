// TEXT-EDIT P1: Blink's grapheme / backspace state machines and the key rows of the editing model, against Chrome 159's own behaviour.
// The golden (text_edit_golden_chrome.inc) was recorded in headless Chrome 159 through CDP editing commands (moveLeft, moveRight,
// deleteBackward, deleteForward) by native/scripts/gen_text_edit_golden.mjs, one row per string with the result at every caret stop.
// Pure C++: compiles the engine's editing sources directly, no host, no ABI.
#include "../src/editing/text_edit.h"
#include "../src/editing/text_properties.h"
#include "../src/editing/text_segmentation.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace aether::editing;

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }

struct golden_row {
    const char* name;
    std::vector<unsigned> units;
    std::vector<int> left, right, backspace, del;
};
static const golden_row kGolden[] = {
#include "text_edit_golden_chrome.inc"
};

static std::u16string text_of(const golden_row& row) {
    std::u16string s;
    for (const auto u : row.units) s.push_back(static_cast<char16_t>(u));
    return s;
}

static edit_result key(std::u16string_view value, std::size_t caret, edit_key k, std::uint32_t mods = 0) {
    edit_command command;
    command.kind = edit_command_kind::key_down;
    command.key = k;
    command.modifiers = mods;
    return apply_edit(command, value, {caret, caret}, {});
}

static void golden() {
    int probes = 0;
    for (const auto& row : kGolden) {
        const std::u16string value = text_of(row);
        for (std::size_t p = 0; p <= value.size(); ++p) {
            if (row.left[p] < 0) continue;
            const std::string where = std::string(row.name) + " p=" + std::to_string(p);
            const auto left = key(value, p, edit_key::left);
            expect(left.consumed && left.selection.anchor == static_cast<std::size_t>(row.left[p]) && left.selection.focus == left.selection.anchor,
                   where + " ArrowLeft -> " + std::to_string(left.selection.focus) + " want " + std::to_string(row.left[p]));
            const auto right = key(value, p, edit_key::right);
            expect(right.consumed && right.selection.focus == static_cast<std::size_t>(row.right[p]),
                   where + " ArrowRight -> " + std::to_string(right.selection.focus) + " want " + std::to_string(row.right[p]));
            // Backspace: the engine removes [replace_start, p) and leaves the caret at replace_start.
            const auto bs = key(value, p, edit_key::backspace);
            const std::size_t removed_bs = bs.value_changed ? bs.replace_end - bs.replace_start : 0;
            expect(removed_bs == static_cast<std::size_t>(row.backspace[p]),
                   where + " Backspace removes " + std::to_string(removed_bs) + " want " + std::to_string(row.backspace[p]));
            if (bs.value_changed) expect(bs.replace_end == p && bs.selection.focus == p - removed_bs && bs.type == input_type::delete_content_backward, where + " Backspace splice");
            const auto fd = key(value, p, edit_key::delete_forward);
            const std::size_t removed_fd = fd.value_changed ? fd.replace_end - fd.replace_start : 0;
            expect(removed_fd == static_cast<std::size_t>(row.del[p]),
                   where + " Delete removes " + std::to_string(removed_fd) + " want " + std::to_string(row.del[p]));
            if (fd.value_changed) expect(fd.replace_start == p && fd.selection.focus == p && fd.type == input_type::delete_content_forward, where + " Delete splice");
            probes += 4;
        }
    }
    expect(probes > 350, "the golden has probes: " + std::to_string(probes));
}

// state_machine_util.cc:19-24,97-101: the virama list and the Lo rule, with the Tamil exclusion; GB11 without ExtPict Extend*.
static void blink_rules() {
    expect(is_indic_syllabic_category_virama(0x094D) && is_indic_syllabic_category_virama(0x09CD) && is_indic_syllabic_category_virama(0x0DCA) &&
           is_indic_syllabic_category_virama(0x11C3F), "virama list");
    expect(!is_indic_syllabic_category_virama(0x0BCD), "Tamil virama U+0BCD is excluded (crbug.com/693687)");
    expect(!is_grapheme_break(0x094D, 0x0937), "virama x Lo does not break (Devanagari ka-virama-ssa)");
    expect(is_grapheme_break(0x0BCD, 0x0BB7), "Tamil virama + Lo breaks");
    expect(is_grapheme_break(0x094D, '1'), "virama + digit breaks");
    expect(!is_grapheme_break(0x200D, 0x1F468), "ZWJ x ExtPict never breaks, whatever precedes the ZWJ");
    expect(is_grapheme_break(0x1100 + 0x100, 0x41), "ordinary break");
    expect(!is_grapheme_break(0x1112, 0x1161) && !is_grapheme_break(0x1161, 0x11AB), "Hangul L V T");
    expect(!is_grapheme_break(0x0E01, 0x0E33), "Thai SARA AM is SpacingMark");
    expect(!is_grapheme_break('\r', '\n') && is_grapheme_break('\n', 'a') && is_grapheme_break('a', '\r'), "GB3-GB5");
    // The Devanagari syllable is one grapheme for forward movement and Backspace still removes one code point (BackspaceStateMachine never asks IsGraphemeBreak).
    const std::u16string deva = u"क्षि";
    expect(next_grapheme_boundary_of(deva, 0) == 4, "forward grapheme over the whole syllable");
    expect(previous_grapheme_boundary_of(deva, 4) == 0, "backward grapheme over the whole syllable");
    expect(previous_backward_deletion_offset_of(deva, 4) == 3, "backspace removes only the matra");
}

// Properties the ICU-backed Blink calls need (generated Unicode 15.1 table).
static void properties() {
    expect(grapheme_cluster_break(0x1F1E6) == grapheme_break::regional_indicator, "RI");
    expect(grapheme_cluster_break(0xAC00) == grapheme_break::lv && grapheme_cluster_break(0xAC01) == grapheme_break::lvt, "Hangul LV / LVT");
    expect(grapheme_cluster_break(0x0300) == grapheme_break::extend && grapheme_cluster_break(0x0903) == grapheme_break::spacing_mark, "Extend / SpacingMark");
    expect(grapheme_cluster_break(0x0600) == grapheme_break::prepend && grapheme_cluster_break(0x200D) == grapheme_break::zwj, "Prepend / ZWJ");
    expect(is_other_letter(0x0937) && is_other_letter(0xAC00) && !is_other_letter('1') && !is_other_letter(0x0300), "Lo");
    expect(is_extended_pictographic(0x1F600) && is_extended_pictographic(0x2764) && !is_extended_pictographic('a'), "ExtPict");
    expect(is_emoji('1') && is_emoji('#') && is_emoji(0x00A9) && is_extended_pictographic_gb11('1'), "Emoji includes the keycap bases (GB11 helper)");
    expect(is_emoji_modifier_base(0x1F44D) && !is_emoji_modifier_base(0x1F600), "Emoji_Modifier_Base");
    expect(is_variation_selector(0xFE0F) && is_variation_selector(0xE0100) && !is_variation_selector(0xFE10), "Variation_Selector");
    expect(has_combining_class(0x0301) && !has_combining_class('a'), "combining class");
    expect(is_modifier(0x1F3FB) && is_modifier(0x1F3FF) && !is_modifier(0x1F3FA), "IsModifier");
    expect(is_emoji_tag_sequence(0xE0067) && !is_emoji_tag_sequence(0xE007F), "tag sequence characters");
}

// editing_utilities.cc:753-791 shortcuts and range limits.
static void utilities() {
    const std::u16string s = u"ab";
    expect(next_grapheme_boundary_of(s, 1) == 2 && next_grapheme_boundary_of(s, 0) == 1, "next in ASCII");
    expect(previous_grapheme_boundary_of(s, 2) == 1 && previous_grapheme_boundary_of(s, 1) == 0, "previous in ASCII");
    expect(previous_backward_deletion_offset_of(s, 1) == 0, "current <= 1 -> 0");
    const std::u16string rtl = u"á";   // Backspace removes only the mark, Delete (forward grapheme) both
    expect(previous_backward_deletion_offset_of(rtl, 2) == 1 && next_grapheme_boundary_of(rtl, 0) == 2, "mark");
}

int main() {
    golden();
    blink_rules();
    properties();
    utilities();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("text_edit_boundaries OK");
    return 0;
}
