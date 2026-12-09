#pragma once
// TEXT-EDIT P1: the Unicode properties read by the Blink editing state machines (see text_edit_tables.inc / gen_text_edit_tables.py).
//
// Blink asks ICU (u_getIntPropertyValue / u_hasBinaryProperty); this engine carries a generated Unicode 15.1 range table instead. Chrome 159 ships
// a newer ICU, so code points assigned after 15.1 (new scripts, new emoji) are "Other" here (documented difference, work/TEXT-EDIT/P1.md).
#include <cstdint>

namespace aether::editing {

// ICU UGraphemeClusterBreak (the subset state_machine_util.cc:36-110 branches on, plus the rest for completeness).
enum class grapheme_break : std::uint8_t {
    other, cr, lf, control, extend, zwj, regional_indicator, prepend, spacing_mark, l, v, t, lv, lvt
};

grapheme_break grapheme_cluster_break(char32_t code_point);                  // UCHAR_GRAPHEME_CLUSTER_BREAK
bool is_other_letter(char32_t code_point);                                    // UCHAR_GENERAL_CATEGORY == U_OTHER_LETTER (Lo)
bool is_variation_selector(char32_t code_point);                              // UCHAR_VARIATION_SELECTOR
bool has_combining_class(char32_t code_point);                                // u_getCombiningClass(c) != 0
bool is_emoji(char32_t code_point);                                           // unicode::IsEmoji (character_emoji.cc:35-42)
bool is_extended_pictographic(char32_t code_point);                           // unicode::IsExtendedPictographic (character.cc:254)
bool is_emoji_modifier_base(char32_t code_point);                             // unicode::IsEmojiModifierBase (character_emoji.cc:62-68)

// character.h:236-238, character_emoji.cc:82-84, character.h:232-234, character.cc:247-252.
inline bool is_modifier(char32_t c) { return c >= 0x1F3FB && c <= 0x1F3FF; }
inline bool is_regional_indicator(char32_t c) { return c >= 0x1F1E6 && c <= 0x1F1FF; }
inline bool is_emoji_keycap_base(char32_t c) { return (c >= '0' && c <= '9') || c == '#' || c == '*'; }
inline bool is_emoji_tag_sequence(char32_t c) { return (c >= 0xE0030 && c <= 0xE0039) || (c >= 0xE0061 && c <= 0xE007A); }
// state_machine_util.h:25-32.
inline bool is_extended_pictographic_gb11(char32_t c) { return is_extended_pictographic(c) || is_emoji(c); }

// Indic_Syllabic_Category=Virama list WITHOUT Tamil U+0BCD (state_machine_util.cc:19-24, crbug.com/693687).
bool is_indic_syllabic_category_virama(char32_t code_point);

} // namespace aether::editing
