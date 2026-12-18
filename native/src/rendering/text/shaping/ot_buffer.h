#pragma once
// Bufer de modelado del motor OpenType propio (T7.1). Reproduce la semantica del bufer de la
// referencia (entrada `info`, salida `out`, cursor `idx`, union de grupos y limites de
// operaciones) para que las sustituciones dejen exactamente los mismos glifos y grupos. A
// diferencia de la referencia, la entrada y la salida son siempre vectores distintos; el
// resultado es el mismo porque la entrada ya consumida no se vuelve a leer.
#include <algorithm>
#include <cstdint>
#include <vector>

#include "unicode_props.h"

namespace aether::rendering::text::shaping {

// Propiedades Unicode empaquetadas igual que la referencia: categoria general en los 5 bits
// bajos, banderas en 0x20..0x80 y un byte alto cuyo significado depende de la categoria (clase
// combinatoria modificada para marcas, ZWJ/ZWNJ/selector de variacion para Cf, tipo de espacio
// para Zs).
enum : std::uint16_t {
 up_gc_mask = 0x001F, up_ignorable = 0x0020, up_hidden = 0x0040, up_continuation = 0x0080,
 up_cf_zwj = 0x0100, up_cf_zwnj = 0x0200, up_cf_vs = 0x0400
};

struct GlyphInfo {
 std::uint32_t codepoint{};   // caracter antes de asignar glifos, glifo despues
 std::uint32_t mask{};
 std::uint32_t cluster{};
 std::uint32_t glyph_index{}; // glifo elegido durante la normalizacion
 std::uint16_t uprops{};
 std::uint16_t glyph_props{};
 std::uint8_t lig_props{};
 std::uint8_t syllable{};
 std::uint8_t shaper_action{}; // dato del modelador de la escritura (forma de union del arabe, estiramiento)
};

struct GlyphPosition {
 std::int32_t x_advance{}, y_advance{}, x_offset{}, y_offset{};
 std::int16_t attach_chain{};
 std::uint8_t attach_type{};
};

enum : std::uint8_t { attach_mark = 1, attach_cursive = 2 };

// --- Accesores de propiedades (mismos nombres conceptuales que la referencia) ---
inline unsigned gc_of(const GlyphInfo& g) noexcept { return g.uprops & up_gc_mask; }
inline bool is_unicode_mark(const GlyphInfo& g) noexcept { return is_mark_category(gc_of(g)); }
inline unsigned modified_cc(const GlyphInfo& g) noexcept { return is_unicode_mark(g) ? g.uprops >> 8 : 0; }
inline void set_modified_cc(GlyphInfo& g, unsigned klass) noexcept {
 if (is_unicode_mark(g)) g.uprops = std::uint16_t((klass << 8) | (g.uprops & 0xFF));
}
inline void set_general_category(GlyphInfo& g, unsigned gc) noexcept {
 // Como la referencia: borra el byte alto.
 g.uprops = std::uint16_t(gc | (g.uprops & (0xFF & ~up_gc_mask)));
}
inline bool is_unicode_space(const GlyphInfo& g) noexcept { return gc_of(g) == gc_Zs; }
inline unsigned space_fallback(const GlyphInfo& g) noexcept { return is_unicode_space(g) ? g.uprops >> 8 : 0; }
inline void set_space_fallback(GlyphInfo& g, unsigned s) noexcept {
 if (is_unicode_space(g)) g.uprops = std::uint16_t((s << 8) | (g.uprops & 0xFF));
}
inline bool is_format(const GlyphInfo& g) noexcept { return gc_of(g) == gc_Cf; }
inline bool is_zwnj(const GlyphInfo& g) noexcept { return is_format(g) && (g.uprops & up_cf_zwnj); }
inline bool is_zwj(const GlyphInfo& g) noexcept { return is_format(g) && (g.uprops & up_cf_zwj); }
inline bool is_hidden(const GlyphInfo& g) noexcept { return g.uprops & up_hidden; }
inline bool is_continuation(const GlyphInfo& g) noexcept { return g.uprops & up_continuation; }

enum : std::uint16_t {
 gpi_base = 0x02, gpi_ligature = 0x04, gpi_mark = 0x08,
 gpi_substituted = 0x10, gpi_ligated = 0x20, gpi_multiplied = 0x40, gpi_preserve = 0x70
};
inline bool substituted(const GlyphInfo& g) noexcept { return g.glyph_props & gpi_substituted; }
inline bool ligated(const GlyphInfo& g) noexcept { return g.glyph_props & gpi_ligated; }
inline bool multiplied(const GlyphInfo& g) noexcept { return g.glyph_props & gpi_multiplied; }
inline bool is_base_glyph(const GlyphInfo& g) noexcept { return g.glyph_props & gpi_base; }
inline bool is_ligature_glyph(const GlyphInfo& g) noexcept { return g.glyph_props & gpi_ligature; }
inline bool is_mark_glyph(const GlyphInfo& g) noexcept { return g.glyph_props & gpi_mark; }
inline bool is_default_ignorable(const GlyphInfo& g) noexcept {
 return (g.uprops & up_ignorable) && !substituted(g);
}

// Propiedades de ligadura: id << 5 | base de ligadura 0x10 | componentes o componente.
inline unsigned lig_id(const GlyphInfo& g) noexcept { return g.lig_props >> 5; }
inline bool ligated_internal(const GlyphInfo& g) noexcept { return g.lig_props & 0x10; }
inline unsigned lig_comp(const GlyphInfo& g) noexcept { return ligated_internal(g) ? 0 : g.lig_props & 0x0F; }
inline unsigned lig_num_comps(const GlyphInfo& g) noexcept {
 return (g.glyph_props & gpi_ligature) && ligated_internal(g) ? g.lig_props & 0x0F : 1;
}
inline unsigned lig_num_comps_in_ligation(const GlyphInfo& g) noexcept {
 return multiplied(g) && lig_comp(g) ? 0 : lig_num_comps(g);
}
inline void set_lig_props_for_ligature(GlyphInfo& g, unsigned id, unsigned comps) noexcept {
 g.lig_props = std::uint8_t((id << 5) | 0x10 | (comps & 0x0F));
}
inline void set_lig_props_for_mark(GlyphInfo& g, unsigned id, unsigned comp) noexcept {
 g.lig_props = std::uint8_t((id << 5) | (comp & 0x0F));
}

// Banderas del bufer (equivalen a las banderas de trabajo de la referencia).
struct BufferFlags {
 bool default_ignorables{}, cgj{}, continuations{}, space_fallback{}, gpos_attachment{}, arabic_stch{};
};

class Buffer {
public:
 std::vector<GlyphInfo> info, out;
 std::vector<GlyphPosition> pos;
 unsigned len{}, idx{}, out_len{};
 bool have_output{}, successful{true};
 long long max_ops{};
 unsigned max_len{};
 std::uint8_t serial{};
 std::uint32_t random_state{1};
 BufferFlags flags;

 void reset_limits() {
  const unsigned long long l = len;
  max_len = unsigned(std::max<unsigned long long>(std::min<unsigned long long>(l * 256, 0xFFFFFFFFull), 65536));
  max_ops = (long long)std::max<unsigned long long>(l * 4096, 65536);
 }

 GlyphInfo& cur(unsigned i = 0) { return info[idx + i]; }
 GlyphInfo& prev() { return out[out_len ? out_len - 1 : 0]; }
 GlyphPosition& cur_pos() { return pos[idx]; }
 unsigned backtrack_len() const noexcept { return have_output ? out_len : idx; }
 unsigned lookahead_len() const noexcept { return len - idx; }
 std::uint8_t next_serial() noexcept { return ++serial ? serial : ++serial; }

 bool ensure(unsigned size) {
  if (size > max_len) { successful = false; return false; }
  return successful;
 }

 void clear_output() {
  have_output = true;
  out_len = 0;
 }

 void put_out(unsigned i, const GlyphInfo& g) {
  if (out.size() <= i) out.resize(std::size_t(i) + 1);
  out[i] = g;
 }

 bool next_glyph() {
  if (have_output) {
   if (!ensure(out_len + 1)) return false;
   put_out(out_len, info[idx]);
   out_len++;
  }
  idx++;
  return true;
 }
 bool next_glyphs(unsigned n) {
  if (have_output) {
   if (!ensure(out_len + n)) return false;
   if (out.size() < std::size_t(out_len) + n) out.resize(std::size_t(out_len) + n);
   std::copy(info.begin() + idx, info.begin() + idx + n, out.begin() + out_len);
   out_len += n;
  }
  idx += n;
  return true;
 }
 void skip_glyph() noexcept { idx++; }

 bool replace_glyphs(unsigned num_in, unsigned num_out, const std::uint32_t* glyphs) {
  if (!ensure(out_len + num_out)) return false;
  merge_clusters(idx, idx + num_in);
  const GlyphInfo orig = idx < len ? info[idx] : (out_len ? out[out_len - 1] : GlyphInfo{});
  for (unsigned i = 0; i < num_out; ++i) {
   GlyphInfo g = orig;
   g.codepoint = glyphs[i];
   put_out(out_len + i, g);
  }
  idx += num_in;
  out_len += num_out;
  return true;
 }
 bool replace_glyph(std::uint32_t g) { return replace_glyphs(1, 1, &g); }
 bool output_glyph(std::uint32_t g) { return replace_glyphs(0, 1, &g); }
 bool output_info(const GlyphInfo& g) {
  if (!ensure(out_len + 1)) return false;
  put_out(out_len, g);
  out_len++;
  return true;
 }

 bool sync() {
  bool ret = false;
  if (successful && next_glyphs(len - idx)) {
   info.swap(out);
   len = out_len;
   info.resize(len);
   ret = true;
  }
  have_output = false;
  out_len = 0;
  idx = 0;
  return ret;
 }

 bool shift_forward(unsigned count) {
  if (!ensure(len + count)) return false;
  max_ops -= len - idx;
  if (max_ops < 0) { successful = false; return false; }
  info.resize(std::size_t(len) + count);
  std::move_backward(info.begin() + idx, info.begin() + len, info.begin() + len + count);
  if (idx + count > len)
   std::fill(info.begin() + len, info.begin() + idx + count, GlyphInfo{});
  len += count;
  idx += count;
  return true;
 }

 // `i` es un indice del bufer de salida.
 bool move_to(unsigned i) {
  if (!have_output) { idx = i; return true; }
  if (!successful) return false;
  if (out_len < i) {
   const unsigned count = i - out_len;
   if (!ensure(out_len + count)) return false;
   max_ops -= count;
   if (max_ops < 0) { successful = false; return false; }
   if (out.size() < std::size_t(out_len) + count) out.resize(std::size_t(out_len) + count);
   std::copy(info.begin() + idx, info.begin() + idx + count, out.begin() + out_len);
   idx += count;
   out_len += count;
  } else if (out_len > i) {
   const unsigned count = out_len - i;
   if (idx < count && !shift_forward(count - idx)) return false;
   max_ops -= count;
   if (max_ops < 0) { successful = false; return false; }
   idx -= count;
   out_len -= count;
   std::copy(out.begin() + out_len, out.begin() + out_len + count, info.begin() + idx);
  }
  return true;
 }

 void merge_clusters(unsigned start, unsigned end) {
  if (end - start < 2) return;
  max_ops -= end - start;
  if (max_ops < 0) successful = false;
  unsigned cluster = info[start].cluster;
  for (unsigned i = start + 1; i < end; ++i) cluster = std::min(cluster, info[i].cluster);
  if (cluster != info[end - 1].cluster)
   while (end < len && info[end - 1].cluster == info[end].cluster) end++;
  if (cluster != info[start].cluster)
   while (idx < start && info[start - 1].cluster == info[start].cluster) start--;
  if (idx == start && info[start].cluster != cluster)
   for (unsigned i = out_len; i && out[i - 1].cluster == info[start].cluster; --i) out[i - 1].cluster = cluster;
  for (unsigned i = start; i < end; ++i) info[i].cluster = cluster;
 }

 void merge_out_clusters(unsigned start, unsigned end) {
  if (end - start < 2) return;
  max_ops -= end - start;
  if (max_ops < 0) successful = false;
  unsigned cluster = out[start].cluster;
  for (unsigned i = start + 1; i < end; ++i) cluster = std::min(cluster, out[i].cluster);
  while (start && out[start - 1].cluster == out[start].cluster) start--;
  while (end < out_len && out[end - 1].cluster == out[end].cluster) end++;
  if (end == out_len)
   for (unsigned i = idx; i < len && info[i].cluster == out[end - 1].cluster; ++i) info[i].cluster = cluster;
  for (unsigned i = start; i < end; ++i) out[i].cluster = cluster;
 }

 void delete_glyph() {
  const unsigned cluster = info[idx].cluster;
  if ((idx + 1 < len && cluster == info[idx + 1].cluster) || (out_len && cluster == out[out_len - 1].cluster)) {
   // el grupo sobrevive
  } else if (out_len) {
   if (cluster < out[out_len - 1].cluster) {
    const unsigned old = out[out_len - 1].cluster;
    for (unsigned i = out_len; i && out[i - 1].cluster == old; --i) out[i - 1].cluster = cluster;
   }
  } else if (idx + 1 < len) {
   merge_clusters(idx, idx + 2);
  }
  skip_glyph();
 }

 template <class Filter>
 void delete_glyphs_inplace(Filter filter) {
  unsigned j = 0;
  const unsigned count = len;
  for (unsigned i = 0; i < count; ++i) {
   if (filter(info[i])) {
    const unsigned cluster = info[i].cluster;
    if (i + 1 < count && cluster == info[i + 1].cluster) continue;
    if (j) {
     if (cluster < info[j - 1].cluster) {
      const unsigned old = info[j - 1].cluster;
      for (unsigned k = j; k && info[k - 1].cluster == old; --k) info[k - 1].cluster = cluster;
     }
     continue;
    }
    if (i + 1 < count) merge_clusters(i, i + 2);
    continue;
   }
   if (j != i) { info[j] = info[i]; pos[j] = pos[i]; }
   j++;
  }
  len = j;
  info.resize(len);
  pos.resize(len);
 }

 // Ordenacion por insercion estable de [start, end) segun la clase combinatoria modificada.
 void sort_by_combining_class(unsigned start, unsigned end) {
  for (unsigned i = start + 1; i < end; ++i) {
   unsigned j = i;
   while (j > start && modified_cc(info[j - 1]) > modified_cc(info[i])) j--;
   if (i == j) continue;
   merge_clusters(j, i + 1);
   const GlyphInfo t = info[i];
   std::move_backward(info.begin() + j, info.begin() + i, info.begin() + i + 1);
   info[j] = t;
  }
 }

 void reverse_range(unsigned start, unsigned end) {
  std::reverse(info.begin() + start, info.begin() + end);
  if (pos.size() >= end) std::reverse(pos.begin() + start, pos.begin() + end);
 }
 void reverse() { reverse_range(0, len); }
};

} // namespace aether::rendering::text::shaping
