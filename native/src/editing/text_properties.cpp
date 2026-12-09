#include "text_properties.h"

#include <algorithm>
#include <array>

namespace aether::editing {
namespace {

constexpr std::uint16_t kGcbMask = 0xF, kLo = 0x10, kEmoji = 0x20, kEmojiModifierBase = 0x40, kExtPict = 0x80, kCcc = 0x100, kVs = 0x200;

struct row { char32_t first, last; std::uint16_t flags; };
constexpr row kRows[] = {
#include "text_edit_tables.inc"
};

std::uint16_t flags_of(char32_t c) {
    const auto it = std::upper_bound(std::begin(kRows), std::end(kRows), c, [](char32_t value, const row& r) { return value < r.first; });
    if (it == std::begin(kRows)) return 0;
    const row& r = *(it - 1);
    return c <= r.last ? r.flags : std::uint16_t{0};
}

// state_machine_util.cc:19-24; sorted (binary search).
constexpr auto kViramaList = std::to_array<char32_t>({
    0x094D, 0x09CD, 0x0A4D, 0x0ACD, 0x0B4D, 0x0C4D, 0x0CCD, 0x0D4D, 0x0DCA, 0x1B44, 0xA8C4, 0xA9C0,
    0x11046, 0x110B9, 0x111C0, 0x11235, 0x1134D, 0x11442, 0x114C2, 0x115BF, 0x1163F, 0x116B6, 0x11C3F,
});

} // namespace

grapheme_break grapheme_cluster_break(char32_t c) {
    // Precomposed Hangul syllables: LV when (c - AC00) % 28 == 0, else LVT (Unicode 3.12; ICU table is derived from it).
    if (c >= 0xAC00 && c <= 0xD7A3) return (c - 0xAC00) % 28 == 0 ? grapheme_break::lv : grapheme_break::lvt;
    return static_cast<grapheme_break>(flags_of(c) & kGcbMask);
}
bool is_other_letter(char32_t c) { return (c >= 0xAC00 && c <= 0xD7A3) || (flags_of(c) & kLo) != 0; }
bool is_variation_selector(char32_t c) { return (flags_of(c) & kVs) != 0; }
bool has_combining_class(char32_t c) { return (flags_of(c) & kCcc) != 0; }
bool is_emoji(char32_t c) { return (flags_of(c) & kEmoji) != 0; }
bool is_extended_pictographic(char32_t c) { return (flags_of(c) & kExtPict) != 0; }
bool is_emoji_modifier_base(char32_t c) { return (flags_of(c) & kEmojiModifierBase) != 0; }
bool is_indic_syllabic_category_virama(char32_t c) { return std::binary_search(kViramaList.begin(), kViramaList.end(), c); }

} // namespace aether::editing
