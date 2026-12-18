#pragma once
// Lectura de las tablas OpenType de disposicion (GDEF, GSUB, GPOS, kern, hmtx) para el
// modelado propio (T7.1). La fuente es dato no confiable: todo se lee en su sitio con una
// vista que devuelve cero fuera de rango y trata un desplazamiento nulo o fuera de la tabla
// como subtabla vacia. Nada se reserva en funcion de los contadores de la fuente salvo lo que
// cabe en los bytes que de verdad hay, asi que una fuente rota da un modelado pobre, nunca un
// fallo.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace aether::rendering::text::shaping {

constexpr std::uint32_t make_tag(char a, char b, char c, char d) noexcept {
 return (std::uint32_t(std::uint8_t(a)) << 24) | (std::uint32_t(std::uint8_t(b)) << 16) |
        (std::uint32_t(std::uint8_t(c)) << 8) | std::uint32_t(std::uint8_t(d));
}

inline constexpr unsigned not_covered = 0xFFFFFFFFu;

// Vista de bytes big-endian que nunca lee fuera de su rango.
struct View {
 const std::uint8_t* p{};
 std::size_t n{};

 explicit operator bool() const noexcept { return n != 0; }
 std::uint8_t u8(std::size_t o) const noexcept { return o < n ? p[o] : 0; }
 std::uint16_t u16(std::size_t o) const noexcept {
  return o < n && n - o >= 2 ? std::uint16_t((unsigned(p[o]) << 8) | p[o + 1]) : 0;
 }
 std::int16_t s16(std::size_t o) const noexcept { return std::int16_t(u16(o)); }
 std::uint32_t u32(std::size_t o) const noexcept {
  return o < n && n - o >= 4 ? (std::uint32_t(p[o]) << 24) | (std::uint32_t(p[o + 1]) << 16) |
                                   (std::uint32_t(p[o + 2]) << 8) | p[o + 3]
                             : 0;
 }
 // Subvista desde un desplazamiento; nula si el desplazamiento es 0 o cae fuera.
 View at(std::size_t o) const noexcept { return o == 0 || o >= n ? View{} : View{p + o, n - o}; }
 View off16(std::size_t o) const noexcept { return at(u16(o)); }
 View off32(std::size_t o) const noexcept { return at(u32(o)); }
 // Cuantos elementos de `size` bytes caben a partir de `o` (cota para los contadores).
 std::size_t fit(std::size_t o, std::size_t count, std::size_t size) const noexcept {
  if (o >= n || !size) return 0;
  return std::min(count, (n - o) / size);
 }
};

// Coverage (formatos 1 y 2). Devuelve el indice de cobertura o `not_covered`.
inline unsigned coverage_index(View c, std::uint32_t g) noexcept {
 if (!c) return not_covered;
 const unsigned format = c.u16(0);
 if (format == 1) {
  std::size_t lo = 0, hi = c.fit(4, c.u16(2), 2);
  while (lo < hi) {
   const std::size_t mid = (lo + hi) / 2;
   const unsigned v = c.u16(4 + mid * 2);
   if (g < v) hi = mid;
   else if (g > v) lo = mid + 1;
   else return unsigned(mid);
  }
  return not_covered;
 }
 if (format == 2) {
  std::size_t lo = 0, hi = c.fit(4, c.u16(2), 6);
  while (lo < hi) {
   const std::size_t mid = (lo + hi) / 2;
   const std::size_t r = 4 + mid * 6;
   const unsigned first = c.u16(r), last = c.u16(r + 2);
   if (g < first) hi = mid;
   else if (g > last) lo = mid + 1;
   else return first <= last ? unsigned(c.u16(r + 4)) + (g - first) : not_covered;
  }
  return not_covered;
 }
 return not_covered;
}

// ClassDef (formatos 1 y 2). Clase 0 para todo lo no listado.
inline unsigned class_of(View c, std::uint32_t g) noexcept {
 if (!c) return 0;
 const unsigned format = c.u16(0);
 if (format == 1) {
  const unsigned start = c.u16(2);
  const std::size_t count = c.fit(6, c.u16(4), 2);
  return g >= start && g - start < count ? c.u16(6 + (g - start) * 2) : 0;
 }
 if (format == 2) {
  std::size_t lo = 0, hi = c.fit(4, c.u16(2), 6);
  while (lo < hi) {
   const std::size_t mid = (lo + hi) / 2;
   const std::size_t r = 4 + mid * 6;
   const unsigned first = c.u16(r), last = c.u16(r + 2);
   if (g < first) hi = mid;
   else if (g > last) lo = mid + 1;
   else return c.u16(r + 4);
  }
 }
 return 0;
}

// Propiedades de glifo (mismos valores que la referencia, para poder comparar trazas).
enum : std::uint16_t {
 gp_base = 0x02, gp_ligature = 0x04, gp_mark = 0x08, gp_class_mask = 0x0E,
 gp_substituted = 0x10, gp_ligated = 0x20, gp_multiplied = 0x40,
 gp_preserve = gp_substituted | gp_ligated | gp_multiplied
};

enum LookupFlag : std::uint32_t {
 lf_right_to_left = 0x0001, lf_ignore_base = 0x0002, lf_ignore_ligatures = 0x0004,
 lf_ignore_marks = 0x0008, lf_ignore_flags = 0x000E, lf_use_mark_filtering_set = 0x0010,
 lf_mark_attachment_type = 0xFF00
};

// Tablas de una cara. Las vistas apuntan a los bytes de la fuente, que deben seguir vivos.
class LayoutTables {
public:
 static constexpr std::uint32_t tag_GDEF = make_tag('G', 'D', 'E', 'F');
 static constexpr std::uint32_t tag_GSUB = make_tag('G', 'S', 'U', 'B');
 static constexpr std::uint32_t tag_GPOS = make_tag('G', 'P', 'O', 'S');

 LayoutTables() = default;
 // `face_offset`: inicio de la cabecera sfnt (0 salvo en colecciones).
 explicit LayoutTables(std::span<const std::uint8_t> font, std::size_t face_offset = 0) noexcept {
  file_ = View{font.data(), font.size()};
  const View sfnt = face_offset ? file_.at(face_offset) : file_;
  const std::size_t count = sfnt.fit(12, sfnt.u16(4), 16);
  for (std::size_t i = 0; i < count; ++i) {
   const std::size_t r = 12 + i * 16;
   const std::uint32_t tag = sfnt.u32(r), off = sfnt.u32(r + 8), len = sfnt.u32(r + 12);
   if (off >= file_.n || len > file_.n - off || !len) continue;
   const View v{file_.p + off, len};
   switch (tag) {
    case make_tag('G', 'D', 'E', 'F'): if (!gdef_) gdef_ = v; break;
    case make_tag('G', 'S', 'U', 'B'): if (!gsub_) gsub_ = v; break;
    case make_tag('G', 'P', 'O', 'S'): if (!gpos_) gpos_ = v; break;
    case make_tag('k', 'e', 'r', 'n'): if (!kern_) kern_ = v; break;
    case make_tag('h', 'm', 't', 'x'): if (!hmtx_) hmtx_ = v; break;
    case make_tag('h', 'h', 'e', 'a'): if (!hhea_) hhea_ = v; break;
    case make_tag('m', 'a', 'x', 'p'): if (!maxp_) maxp_ = v; break;
    case make_tag('h', 'e', 'a', 'd'): if (!head_) head_ = v; break;
    case make_tag('g', 'l', 'y', 'f'): if (!glyf_) glyf_ = v; break;
    case make_tag('l', 'o', 'c', 'a'): if (!loca_) loca_ = v; break;
    default: break;
   }
  }
  // Una tabla de disposicion se usa solo con version mayor 1 (como la referencia, que
  // descarta entera la tabla que no valida).
  if (gsub_.u16(0) != 1) gsub_ = {};
  if (gpos_.u16(0) != 1) gpos_ = {};
  if (gdef_.u16(0) != 1) gdef_ = {};
  num_glyphs_ = maxp_.u16(4);
  upem_ = head_.u16(18);
  num_hmetrics_ = std::min<std::size_t>(hhea_.u16(34), hmtx_.n / 4);
 num_bearings_ = std::max<std::size_t>(num_glyphs_, num_hmetrics_);
 if ((num_bearings_ - num_hmetrics_) * 2 > hmtx_.n - num_hmetrics_ * 4)
  num_bearings_ = num_hmetrics_ + (hmtx_.n - num_hmetrics_ * 4) / 2;
 if (!num_hmetrics_) num_bearings_ = 0;
 if (head_.u16(50) > 1 || head_.u16(52) > 0 || head_.n < 54) glyf_ = loca_ = {};
 short_loca_ = head_.u16(50) == 0;
 if (glyf_ && loca_) {
  const std::size_t entries = loca_.n / (short_loca_ ? 2 : 4);
  glyf_glyphs_ = unsigned(std::min<std::size_t>(std::max<std::size_t>(entries, 1) - 1, num_glyphs_));
 }
  if (gdef_) {
   glyph_class_def_ = gdef_.off16(4);
   mark_attach_class_def_ = gdef_.off16(10);
   if (gdef_.u32(0) >= 0x00010002u) mark_glyph_sets_ = gdef_.off16(12);
  }
  read_kern();
 }

 bool has_gsub() const noexcept { return bool(gsub_); }
 bool has_gpos() const noexcept { return bool(gpos_); }
 bool has_glyph_classes() const noexcept { return bool(glyph_class_def_); }
 View table(int index) const noexcept { return index ? gpos_ : gsub_; }
 unsigned units_per_em() const noexcept { return upem_; }
 unsigned num_glyphs() const noexcept { return num_glyphs_; }

 // Caja de un glifo TrueType (glyf) como la da la referencia: x_bearing es el lsb de hmtx,
 // y_bearing el borde superior y height negativo. Falso si la fuente no tiene contornos glyf.
 struct GlyphExtents {
  std::int32_t x_bearing{}, y_bearing{}, width{}, height{};
 };
 bool glyph_extents(std::uint32_t g, GlyphExtents& e) const noexcept {
  e = {};
  if (g >= glyf_glyphs_) return false;
  const std::size_t start = short_loca_ ? std::size_t(loca_.u16(g * 2)) * 2 : loca_.u32(g * 4);
  const std::size_t end = short_loca_ ? std::size_t(loca_.u16(g * 2 + 2)) * 2 : loca_.u32(g * 4 + 4);
  if (start > end || end > glyf_.n || end - start < 10) return true;
  const View h{glyf_.p + start, end - start};
  if (h.s16(0) == 0) return true;
  const int x0 = h.s16(2), y0 = h.s16(4), x1 = h.s16(6), y1 = h.s16(8);
  int lsb = std::min(x0, x1);
  if (g < num_hmetrics_) lsb = hmtx_.s16(g * 4 + 2);
  else if (g < num_bearings_) lsb = hmtx_.s16(num_hmetrics_ * 4 + (g - num_hmetrics_) * 2);
  else lsb = 0;
  e.x_bearing = lsb;
  e.y_bearing = std::max(y0, y1);
  e.width = std::max(x0, x1) - std::min(x0, x1);
  e.height = std::min(y0, y1) - std::max(y0, y1);
  return true;
 }

 // Avance horizontal en unidades de diseno.
 std::int32_t h_advance(std::uint32_t g) const noexcept {
  if (!num_hmetrics_) return std::int32_t(upem_ / 2);
  if (num_glyphs_ && g >= num_glyphs_) return 0;
  return hmtx_.u16(std::min<std::size_t>(g, num_hmetrics_ - 1) * 4);
 }

 std::uint16_t glyph_props(std::uint32_t g) const noexcept {
  switch (class_of(glyph_class_def_, g)) {
   case 1: return gp_base;
   case 2: return gp_ligature;
   case 3: return std::uint16_t(gp_mark | (class_of(mark_attach_class_def_, g) << 8));
   default: return 0;
  }
 }

 unsigned mark_set_count() const noexcept {
  return mark_glyph_sets_.u16(0) == 1 ? mark_glyph_sets_.u16(2) : 0;
 }
 bool mark_set_covers(unsigned set, std::uint32_t g) const noexcept {
  if (set >= mark_set_count()) return false;
  return coverage_index(mark_glyph_sets_.off32(4 + std::size_t(set) * 4), g) != not_covered;
 }
 // Un conjunto de marcas inexistente anula la bandera (igual que la referencia).
 std::uint32_t sanitize_lookup_props(std::uint32_t props) const noexcept {
  if ((props & lf_use_mark_filtering_set) && (props >> 16) >= mark_set_count())
   return props & ~std::uint32_t(lf_use_mark_filtering_set);
  return props;
 }

 // Tabla `kern` heredada: solo subtablas de formato 0.
 struct KernSubtable { View pairs; std::size_t count; bool cross_stream; bool horizontal; bool variation; bool backwards; };
 const std::vector<KernSubtable>& kern_subtables() const noexcept { return kern_subtables_; }
 bool has_kerning() const noexcept { return kern_has_data_; }
 bool has_cross_kerning() const noexcept { return kern_cross_; }
 bool has_machine_kerning() const noexcept { return kern_machine_; }
 static std::int32_t kern_pair(const KernSubtable& s, std::uint32_t left, std::uint32_t right) noexcept {
  const std::uint32_t key = (left << 16) | right;
  std::size_t lo = 0, hi = s.count;
  while (lo < hi) {
   const std::size_t mid = (lo + hi) / 2;
   const std::uint32_t v = s.pairs.u32(mid * 6);
   if (key < v) hi = mid;
   else if (key > v) lo = mid + 1;
   else return s.pairs.s16(mid * 6 + 4);
  }
  return 0;
 }

private:
 void read_kern() noexcept {
  if (!kern_) return;
  const unsigned major = kern_.u16(0);
  if (major == 0) {
   // Version de Microsoft: cabecera de 4 bytes, subtablas de 6.
   const std::size_t count = kern_.u16(2);
   kern_has_data_ = kern_.u32(0) != 0;
   std::size_t off = 4;
   for (std::size_t i = 0; i < count && off < kern_.n && i < 0x10000; ++i) {
    const View st = kern_.at(off);
    const unsigned length = st.u16(2), format = st.u8(4), coverage = st.u8(5);
    if (coverage & 0x04) kern_cross_ = true;
    if (format == 1) kern_machine_ = true;
    if (format == 0) {
     const View pairs = st.at(14);
     kern_subtables_.push_back({pairs, pairs.fit(0, st.u16(6), 6), bool(coverage & 0x04),
                                bool(coverage & 0x01), false, false});
    }
    // La longitud de la ultima subtabla no es fiable en fuentes grandes; no hace falta.
    if (length < 6) break;
    off += length;
   }
  } else if (major == 1) {
   // Version de Apple: cabecera de 8 bytes, subtablas de 8.
   const std::size_t count = kern_.u32(4);
   kern_has_data_ = kern_.u32(0) != 0;
   std::size_t off = 8;
   for (std::size_t i = 0; i < count && off < kern_.n && i < 0x10000; ++i) {
    const View st = kern_.at(off);
    const std::uint32_t length = st.u32(0);
    const unsigned coverage = st.u8(4), format = st.u8(5);
    if (coverage & 0x40) kern_cross_ = true;
    if (format == 1) kern_machine_ = true;
    if (format == 0) {
     const View pairs = st.at(16);
     kern_subtables_.push_back({pairs, pairs.fit(0, st.u16(8), 6), bool(coverage & 0x40),
                                !(coverage & 0x80), bool(coverage & 0x20), false});
    }
    if (length < 8) break;
    off += length;
   }
  }
 }

 View file_, gdef_, gsub_, gpos_, kern_, hmtx_, hhea_, maxp_, head_, glyf_, loca_;
 std::size_t num_bearings_{};
 unsigned glyf_glyphs_{};
 bool short_loca_{true};
 View glyph_class_def_, mark_attach_class_def_, mark_glyph_sets_;
 unsigned num_glyphs_{}, upem_{};
 std::size_t num_hmetrics_{};
 std::vector<KernSubtable> kern_subtables_;
 bool kern_has_data_{}, kern_cross_{}, kern_machine_{};
};

// Acceso a la lista de lookups de GSUB o GPOS.
struct LookupView {
 View lookup;
 unsigned type{};       // tipo ya resuelto si es extension (todos los subtipos iguales)
 std::uint32_t props{}; // bandera | conjunto de marcas << 16
 std::size_t subtables{};
 bool valid() const noexcept { return bool(lookup); }
};

inline std::size_t lookup_count(View table) noexcept {
 const View list = table.off16(8);
 return list.fit(2, list.u16(0), 2);
}

inline LookupView lookup_at(View table, std::size_t index, bool gpos) noexcept {
 const View list = table.off16(8);
 if (index >= list.fit(2, list.u16(0), 2)) return {};
 LookupView l;
 l.lookup = list.off16(2 + index * 2);
 if (!l.lookup) return {};
 l.type = l.lookup.u16(0);
 const unsigned flag = l.lookup.u16(2);
 l.subtables = l.lookup.fit(6, l.lookup.u16(4), 2);
 l.props = flag;
 if (flag & lf_use_mark_filtering_set) l.props |= std::uint32_t(l.lookup.u16(6 + l.subtables * 2)) << 16;
 const unsigned extension = gpos ? 9 : 7;
 if (l.type == extension && l.subtables) {
  const View first = l.lookup.off16(6);
  l.type = first.u16(0) == 1 ? first.u16(2) : 0;
 }
 return l;
}

// Subtabla `i`, ya desenvuelta si el lookup es de extension. `type` sale con su tipo real.
inline View subtable_at(const LookupView& l, std::size_t i, bool gpos, unsigned& type) noexcept {
 View s = l.lookup.off16(6 + i * 2);
 type = l.lookup.u16(0);
 const unsigned extension = gpos ? 9 : 7;
 if (type == extension) {
  if (s.u16(0) != 1) { type = 0; return {}; }
  type = s.u16(2);
  if (type == extension || type != l.type) { type = 0; return {}; }
  s = s.off32(4);
 }
 return s;
}

// Escritura e idioma elegidos en una tabla, con el mismo orden de busqueda que la referencia:
// las etiquetas de la escritura, 'DFLT', 'dflt' y 'latn'; dentro, el idioma pedido, 'dflt' y
// el sistema de idioma por defecto.
struct LangSysChoice {
 View langsys;
 std::uint32_t chosen_script{};
 bool found_script{};
};

inline LangSysChoice choose_langsys(View table, std::span<const std::uint32_t> script_tags,
                                    std::span<const std::uint32_t> language_tags) noexcept {
 LangSysChoice out;
 const View scripts = table.off16(4);
 const std::size_t script_count = scripts.fit(2, scripts.u16(0), 6);
 auto find_script = [&](std::uint32_t tag) -> View {
  for (std::size_t i = 0; i < script_count; ++i)
   if (scripts.u32(2 + i * 6) == tag) return scripts.at(scripts.u16(6 + i * 6));
  return {};
 };
 View script;
 bool found = false;
 for (std::uint32_t tag : script_tags) {
  script = find_script(tag);
  if (script || [&] { for (std::size_t i = 0; i < script_count; ++i) if (scripts.u32(2 + i * 6) == tag) return true; return false; }()) {
   out.chosen_script = tag; found = true; out.found_script = true; break;
  }
 }
 if (!found) {
  for (std::uint32_t tag : {make_tag('D', 'F', 'L', 'T'), make_tag('d', 'f', 'l', 't'), make_tag('l', 'a', 't', 'n')}) {
   bool present = false;
   for (std::size_t i = 0; i < script_count; ++i) if (scripts.u32(2 + i * 6) == tag) { present = true; break; }
   if (present) { script = find_script(tag); out.chosen_script = tag; found = true; break; }
  }
 }
 if (!found) return out;
 const std::size_t lang_count = script.fit(4, script.u16(2), 6);
 auto find_lang = [&](std::uint32_t tag, View& ls) {
  for (std::size_t i = 0; i < lang_count; ++i)
   if (script.u32(4 + i * 6) == tag) { ls = script.at(script.u16(8 + i * 6)); return true; }
  return false;
 };
 for (std::uint32_t tag : language_tags)
  if (find_lang(tag, out.langsys)) return out;
 if (find_lang(make_tag('d', 'f', 'l', 't'), out.langsys)) return out;
 out.langsys = script.off16(0);
 return out;
}

inline constexpr unsigned no_feature = 0xFFFFu;

inline unsigned required_feature(View langsys) noexcept { return langsys ? langsys.u16(2) : no_feature; }

inline std::uint32_t feature_tag(View table, unsigned index) noexcept {
 const View list = table.off16(6);
 if (index >= list.fit(2, list.u16(0), 6)) return 0;
 return list.u32(2 + std::size_t(index) * 6);
}

// Indices de lookup de una funcion (se descartan los que no existen en la lista).
inline void feature_lookups(View table, unsigned index, std::vector<unsigned>& out) noexcept {
 const View list = table.off16(6);
 if (index >= list.fit(2, list.u16(0), 6)) return;
 const View feature = list.at(list.u16(2 + std::size_t(index) * 6 + 4));
 const std::size_t count = feature.fit(4, feature.u16(2), 2);
 const std::size_t lookups = lookup_count(table);
 for (std::size_t i = 0; i < count; ++i) {
  const unsigned l = feature.u16(4 + i * 2);
  if (l < lookups) out.push_back(l);
 }
}

// Etiqueta -> indice de funcion del sistema de idioma; gana la primera aparicion.
inline bool langsys_feature(View table, View langsys, std::uint32_t tag, unsigned& index) noexcept {
 if (!langsys) return false;
 const std::size_t count = langsys.fit(6, langsys.u16(4), 2);
 for (std::size_t i = 0; i < count; ++i) {
  const unsigned f = langsys.u16(6 + i * 2);
  if (feature_tag(table, f) == tag) { index = f; return true; }
 }
 return false;
}

} // namespace aether::rendering::text::shaping
