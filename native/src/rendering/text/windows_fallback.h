// Reserva de DirectWrite en Windows para Segoe UI Emoji (medida el 23 dic 2026
// con IDWriteFontFallback::MapCharacters, reserva del sistema, familia base
// Segoe UI): de los caracteres que tienen Segoe UI Emoji y Segoe UI Symbol y no
// Segoe UI, estos son los que Windows saca de Segoe UI Emoji; el resto lo saca
// de Segoe UI Symbol (por ejemplo U+25B6, que en Segoe UI Emoji tambien tiene
// capas de color y Direct2D pinta monocromo). El selector U+FE0E o U+FE0F no
// cambia la fuente que elige Windows.
// El host de texto aplica esta lista como cobertura de la familia Segoe UI
// Emoji en la reserva: fuera de ella, esa cara solo se usa si ninguna otra de
// la reserva tiene el caracter.
#ifndef AETHER_RENDERING_TEXT_WINDOWS_FALLBACK_H
#define AETHER_RENDERING_TEXT_WINDOWS_FALLBACK_H
#include <cstdint>
namespace aether::rendering::text::windows_fallback {
struct Range { std::uint32_t first, last; };
inline constexpr const char* emoji_family = "segoe ui emoji";
inline constexpr Range emoji_ranges[] = {
 {0x2139,0x2139},{0x231A,0x23FA},{0x25FD,0x25FE},{0x2600,0x260E},{0x2611,0x2611},{0x2614,0x2618},
 {0x2620,0x263A},{0x2640,0x2640},{0x2642,0x2642},{0x2648,0x2668},{0x267B,0x267B},{0x267E,0x26A1},
 {0x26A7,0x26A7},{0x26AA,0x26C5},{0x26C8,0x26D4},{0x26E9,0x26F8},{0x26FA,0x26FD},{0x2702,0x2702},
 {0x2705,0x270C},{0x270F,0x270F},{0x2712,0x2712},{0x2714,0x2714},{0x2716,0x2716},{0x271D,0x2728},
 {0x2733,0x2734},{0x2744,0x2744},{0x2747,0x2747},{0x274C,0x27BF},{0x2B1B,0x2B50},{0x2B55,0x2B55},
 {0x1F18E,0x1F18E},{0x1F191,0x1F201},{0x1F21A,0x1F21A},{0x1F22F,0x1F22F},{0x1F232,0x1F236},
 {0x1F238,0x1F9C0},
};
}
#endif
