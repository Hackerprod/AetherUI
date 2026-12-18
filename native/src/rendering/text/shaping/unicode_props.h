#pragma once
// Propiedades Unicode que necesita el modelado OpenType propio (T7.1): categoria general,
// clase combinatoria (y la clase "modificada" que usa la reordenacion de marcas), descomposicion
// y composicion canonicas de un paso, ignorables por defecto, selectores de variante, espacios
// con avance de reserva y Extended_Pictographic. Las tablas se generan con
// native/scripts/gen_shaping_tables.py desde la UCD 15.1.
#include <algorithm>
#include <cstdint>
#include <iterator>

namespace aether::rendering::text::shaping {

enum GeneralCategory : std::uint8_t {
 gc_Cc, gc_Cf, gc_Cn, gc_Co, gc_Cs, gc_Ll, gc_Lm, gc_Lo, gc_Lt, gc_Lu, gc_Mc, gc_Me, gc_Mn,
 gc_Nd, gc_Nl, gc_No, gc_Pc, gc_Pd, gc_Pe, gc_Pf, gc_Pi, gc_Po, gc_Ps, gc_Sc, gc_Sk, gc_Sm,
 gc_So, gc_Zl, gc_Zp, gc_Zs
};

namespace unicode_detail {
struct GcRun { std::uint32_t first; std::uint8_t gc; };
struct CccRange { std::uint32_t first, last; std::uint8_t ccc; };
struct Decomposition { std::uint32_t cp, a, b; };
struct Composition { std::uint32_t a, b, ab; };
struct CodeRange { std::uint32_t first, last; };
struct ScriptRun { std::uint32_t first, tag; };
#include "shaping_unicode.inc"

inline constexpr std::uint32_t s_base = 0xAC00, l_base = 0x1100, v_base = 0x1161, t_base = 0x11A7;
inline constexpr std::uint32_t l_count = 19, v_count = 21, t_count = 28, n_count = v_count * t_count,
 s_count = l_count * n_count;

template <class T, std::size_t N>
inline bool in_ranges(const T (&table)[N], std::uint32_t u) noexcept {
 auto it = std::upper_bound(std::begin(table), std::end(table), u,
  [](std::uint32_t v, const T& r) { return v < r.first; });
 return it != std::begin(table) && u <= std::prev(it)->last;
}
} // namespace unicode_detail

inline GeneralCategory general_category(std::uint32_t u) noexcept {
 using namespace unicode_detail;
 if (u > 0x10FFFF) return gc_Cn;
 auto it = std::upper_bound(std::begin(shaping_gc_runs), std::end(shaping_gc_runs), u,
  [](std::uint32_t v, const GcRun& r) { return v < r.first; });
 return static_cast<GeneralCategory>(std::prev(it)->gc);
}

inline bool is_mark_category(unsigned gc) noexcept { return gc == gc_Mn || gc == gc_Mc || gc == gc_Me; }

inline std::uint8_t combining_class(std::uint32_t u) noexcept {
 using namespace unicode_detail;
 auto it = std::upper_bound(std::begin(shaping_ccc_ranges), std::end(shaping_ccc_ranges), u,
  [](std::uint32_t v, const CccRange& r) { return v < r.first; });
 if (it == std::begin(shaping_ccc_ranges)) return 0;
 --it;
 return u <= it->last ? it->ccc : 0;
}

// Clase combinatoria reordenada: las clases de hebreo, arabe, siriaco, telugu, thai, lao y
// tibetano se renumeran para que la ordenacion canonica deje las marcas en el orden en que las
// fuentes esperan encontrarlas (misma tabla que usan los modeladores de referencia).
inline std::uint8_t modified_combining_class(std::uint32_t u) noexcept {
 if (u == 0x1A60 || u == 0x0FC6) return 254;
 if (u == 0x0F39) return 127;
 const std::uint8_t c = combining_class(u);
 switch (c) {
  case 10: return 22; case 11: return 15; case 12: return 16; case 13: return 17;
  case 14: return 23; case 15: return 18; case 16: return 19; case 17: return 20;
  case 18: return 21; case 19: return 14; case 20: return 24; case 21: return 12;
  case 22: return 25; case 23: return 13; case 24: return 10; case 25: return 11;
  case 26: return 26; case 27: return 28; case 28: return 29; case 29: return 30;
  case 30: return 31; case 31: return 32; case 32: return 33; case 33: return 27;
  case 84: return 4; case 91: return 5; case 103: return 3;
  case 130: return 132; case 132: return 131;
  default: return c;
 }
}

// Descomposicion canonica de un paso. b = 0 si la descomposicion es de un solo codigo.
inline bool decompose(std::uint32_t ab, std::uint32_t& a, std::uint32_t& b) noexcept {
 using namespace unicode_detail;
 a = ab; b = 0;
 if (ab >= s_base && ab - s_base < s_count) {
  const std::uint32_t si = ab - s_base;
  if (si % t_count) { a = s_base + (si / t_count) * t_count; b = t_base + si % t_count; }
  else { a = l_base + si / n_count; b = v_base + (si % n_count) / t_count; }
  return true;
 }
 auto it = std::lower_bound(std::begin(shaping_decompositions), std::end(shaping_decompositions), ab,
  [](const Decomposition& d, std::uint32_t v) { return d.cp < v; });
 if (it == std::end(shaping_decompositions) || it->cp != ab) return false;
 a = it->a; b = it->b;
 return true;
}

inline bool compose(std::uint32_t a, std::uint32_t b, std::uint32_t& ab) noexcept {
 using namespace unicode_detail;
 if (a >= s_base && a < s_base + s_count && b > t_base && b < t_base + t_count && !((a - s_base) % t_count)) {
  ab = a + (b - t_base);
  return true;
 }
 if (a >= l_base && a < l_base + l_count && b >= v_base && b < v_base + v_count) {
  ab = s_base + (a - l_base) * n_count + (b - v_base) * t_count;
  return true;
 }
 auto it = std::lower_bound(std::begin(shaping_compositions), std::end(shaping_compositions), a,
  [&](const Composition& c, std::uint32_t) { return c.a < a || (c.a == a && c.b < b); });
 if (it == std::end(shaping_compositions) || it->a != a || it->b != b) return false;
 ab = it->ab;
 return true;
}

// Ignorables por defecto con el mismo recorte que los modeladores de referencia (incluye los
// selectores de variante, las etiquetas y los controles bidireccionales; no Hangul filler).
inline bool is_default_ignorable(std::uint32_t ch) noexcept {
 const std::uint32_t plane = ch >> 16;
 if (plane == 0) {
  switch (ch >> 8) {
   case 0x00: return ch == 0x00AD;
   case 0x03: return ch == 0x034F;
   case 0x06: return ch == 0x061C;
   case 0x17: return ch >= 0x17B4 && ch <= 0x17B5;
   case 0x18: return ch >= 0x180B && ch <= 0x180F;
   case 0x20: return (ch >= 0x200B && ch <= 0x200F) || (ch >= 0x202A && ch <= 0x202E) ||
                     (ch >= 0x2060 && ch <= 0x206F);
   case 0xFE: return (ch >= 0xFE00 && ch <= 0xFE0F) || ch == 0xFEFF;
   case 0xFF: return ch >= 0xFFF0 && ch <= 0xFFF8;
   default: return false;
  }
 }
 if (plane == 1) return ch >= 0x1D173 && ch <= 0x1D17A;
 if (plane == 0xE) return ch >= 0xE0000 && ch <= 0xE0FFF;
 return false;
}

inline bool is_variation_selector(std::uint32_t u) noexcept {
 return (u >= 0xFE00 && u <= 0xFE0F) || (u >= 0xE0100 && u <= 0xE01EF);
}

// Escritura (Script) de un codigo como etiqueta OpenType ('latn', 'arab', 'kana'...);
// script_common para comun y desconocida, script_inherited para heredada.
inline constexpr std::uint32_t script_common = 0, script_inherited = 1;
inline std::uint32_t script_of(std::uint32_t u) noexcept {
 using unicode_detail::shaping_script_runs;
 if (u > 0x10FFFF) return script_common;
 std::size_t lo = 0, hi = std::size(shaping_script_runs);
 while (hi - lo > 1) {
  const std::size_t mid = (lo + hi) / 2;
  if (shaping_script_runs[mid].first <= u) lo = mid; else hi = mid;
 }
 return shaping_script_runs[lo].tag;
}

// Tipo de union arabe tal como lo da ArabicShaping.txt: 0 U, 1 L, 2 R, 3 D (y C), 4 grupo
// ALAPH, 5 grupo DALATH RISH, 7 sin entrada.
inline unsigned joining_entry_of(std::uint32_t u) noexcept {
 using unicode_detail::shaping_joining_runs;
 if (u > 0x10FFFF) return 7;
 std::size_t lo = 0, hi = std::size(shaping_joining_runs);
 while (hi - lo > 1) {
  const std::size_t mid = (lo + hi) / 2;
  if (shaping_joining_runs[mid].first <= u) lo = mid; else hi = mid;
 }
 return unsigned(shaping_joining_runs[lo].tag);
}

inline bool is_extended_pictographic(std::uint32_t u) noexcept {
 return unicode_detail::in_ranges(unicode_detail::shaping_ext_pict, u);
}

// Avance de reserva de los espacios Unicode cuando la fuente no tiene su glifo.
enum SpaceType : std::uint8_t {
 not_space = 0, space_em = 1, space_em_2 = 2, space_em_3 = 3, space_em_4 = 4, space_em_5 = 5,
 space_em_6 = 6, space_em_16 = 16, space_4_em_18, space_plain, space_figure, space_punctuation, space_narrow
};

inline SpaceType space_fallback_type(std::uint32_t u) noexcept {
 switch (u) {
  case 0x0020: case 0x00A0: return space_plain;
  case 0x2000: case 0x2002: return space_em_2;
  case 0x2001: case 0x2003: case 0x3000: return space_em;
  case 0x2004: return space_em_3;
  case 0x2005: return space_em_4;
  case 0x2006: return space_em_6;
  case 0x2007: return space_figure;
  case 0x2008: return space_punctuation;
  case 0x2009: return space_em_5;
  case 0x200A: return space_em_16;
  case 0x202F: return space_narrow;
  case 0x205F: return space_4_em_18;
  default: return not_space;
 }
}

} // namespace aether::rendering::text::shaping
