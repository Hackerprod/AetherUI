#pragma once
// Propiedades de emoji de Unicode (UTS #51) que usa el host de texto: si un
// caracter se pinta como emoji sin selector (Emoji_Presentation) y si forma
// parte de las secuencias con ZWJ (Extended_Pictographic). Tablas generadas por
// native/scripts/gen_emoji_tables.py.
#include <cstddef>
#include <cstdint>

namespace aether::rendering::text::emoji {

struct EmojiRange { std::uint32_t first, last; };
#include "emoji_tables.inc"

template <std::size_t N>
constexpr bool in(const EmojiRange (&r)[N],std::uint32_t cp) noexcept {
 std::size_t lo=0,hi=N;
 while(lo<hi){const auto mid=(lo+hi)/2;if(r[mid].last<cp)lo=mid+1;else hi=mid;}
 return lo<N&&r[lo].first<=cp;
}
constexpr bool presentation(std::uint32_t cp) noexcept { return in(emoji_presentation_ranges,cp); }
constexpr bool pictographic(std::uint32_t cp) noexcept { return in(extended_pictographic_ranges,cp); }
constexpr bool regional_indicator(std::uint32_t cp) noexcept { return cp>=0x1F1E6&&cp<=0x1F1FF; }
constexpr bool skin_tone(std::uint32_t cp) noexcept { return cp>=0x1F3FB&&cp<=0x1F3FF; }
constexpr bool tag_character(std::uint32_t cp) noexcept { return cp>=0xE0020&&cp<=0xE007F; }

} // namespace aether::rendering::text::emoji
