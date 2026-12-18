#pragma once
// Motor de modelado OpenType propio (T7.1): de una secuencia de caracteres a glifos posicionados
// en unidades de diseno, con GSUB (ligaduras, sustituciones contextuales), GPOS (ajuste por
// pares y por clases, marcas sobre bases, ligaduras y otras marcas) y la tabla `kern` heredada.
// Reproduce el modelador por defecto de la referencia (normalizacion, grupos, mascaras de
// funciones, orden de lookups, anchura cero de las marcas) para que el resultado sea el mismo
// glifo a glifo; las pruebas lo comparan con un corpus generado fuera.
#include <algorithm>
#include <bit>
#include <climits>
#include <cstdint>
#include <span>
#include <vector>

#include "../bidi/unicode_bidi.h"
#include "ot_apply.h"
#include "ot_buffer.h"
#include "ot_layout.h"
#include "unicode_props.h"

namespace aether::rendering::text::shaping {

// Acceso de la fuente a sus glifos (cmap y selectores de variacion). El glifo 0 cuenta como
// ausente.
class GlyphSource {
public:
 virtual ~GlyphSource() = default;
 virtual bool nominal_glyph(std::uint32_t u, std::uint32_t& glyph) const = 0;
 virtual bool variation_glyph(std::uint32_t u, std::uint32_t selector, std::uint32_t& glyph) const = 0;
};

struct ShapedGlyph {
 std::uint32_t glyph{};
 std::uint32_t cluster{};
 std::int32_t x_advance{}, y_advance{}, x_offset{}, y_offset{};
 friend bool operator==(const ShapedGlyph&, const ShapedGlyph&) = default;
};

struct PlanLookup {
 unsigned index{};
 std::uint32_t mask{};
 bool auto_zwnj{true}, auto_zwj{true}, random{}, per_syllable{};
};

enum class ShaperKind : std::uint8_t { standard, arabic, hebrew, thai };

struct ShapePlan {
 bool rtl{};                   // direccion pedida (la del plan)
 std::uint8_t script_direction{1}; // direccion horizontal propia de la escritura: 0 ambas, 1 LTR, 2 RTL
 std::uint32_t global_mask{};
 std::vector<PlanLookup> lookups[2];
 std::uint32_t frac_mask{}, numr_mask{}, dnom_mask{}, rtlm_mask{}, kern_mask{};
 bool has_frac{}, requested_kerning{}, fallback_glyph_classes{}, apply_gpos{}, apply_kern{};
 bool zero_marks{}, has_gpos_mark{}, adjust_mark_positioning_when_zeroing{}, fallback_mark_positioning{};
 std::uint32_t chosen_script[2]{};
 // Modelador propio de la escritura (T7.3): arabe y siriaco (union y marcas), hebreo
 // (presentaciones y orden de puntos), tailandes y lao (SARA AM); el resto usa el general.
 ShaperKind shaper{ShaperKind::standard};
 std::uint32_t arabic_masks[8]{}; // isol fina fin2 fin3 medi med2 init y ninguna (0)
 bool arabic_fallback{};         // el arabe necesitaria las formas de presentacion (no implementado)
 bool has_stch{};                // la fuente estira la marca de abreviatura del siriaco ('stch')
 std::size_t stch_lookup_end{SIZE_MAX}; // tras ese numero de lookups GSUB se marcan las piezas de 'stch'
};

namespace plan_detail {

enum : unsigned {
 f_global = 0x01, f_has_fallback = 0x02, f_manual_zwnj = 0x04, f_manual_zwj = 0x08, f_random = 0x20,
 f_global_manual_joiners = f_global | f_manual_zwnj | f_manual_zwj,
};

struct FeatureInfo {
 std::uint32_t tag;
 unsigned max_value, flags, default_value;
 unsigned stage[2];
};

struct FeatureMap {
 std::uint32_t tag;
 unsigned index[2];
 unsigned stage[2];
 unsigned shift;
 std::uint32_t mask, one_mask;
 bool auto_zwnj, auto_zwj, random;
};

inline unsigned bit_storage(unsigned v) noexcept { return v ? 32u - unsigned(std::countl_zero(v)) : 0u; }

// Direccion horizontal propia de una escritura OpenType: 2 RTL, 0 cualquiera, 1 LTR (el resto).
inline std::uint8_t script_direction_of(std::uint32_t tag) noexcept {
 static constexpr char rtl[][5] = {"arab", "hebr", "syrc", "thaa", "cprt", "khar", "phnx", "nko ", "lydi",
                                   "avst", "armi", "phli", "prti", "sarb", "orkh", "samr", "mand", "merc",
                                   "mero", "mani", "mend", "nbat", "narb", "palm", "phlp", "hatr", "adlm",
                                   "rohg", "sogo", "sogd", "elym", "chrs", "yezi", "ougr", "gara", "sidt"};
 static constexpr char either[][5] = {"hung", "ital", "runr", "tfng"};
 for (const auto& t : rtl) if (make_tag(t[0], t[1], t[2], t[3]) == tag) return 2;
 for (const auto& t : either) if (make_tag(t[0], t[1], t[2], t[3]) == tag) return 0;
 return 1;
}

// Funciones de union del arabe en el orden de la especificacion, que es tambien el de las
// acciones de la maquina de union (isol fina fin2 fin3 medi med2 init).
inline constexpr std::uint32_t arabic_feature_tags[7] = {
 make_tag('i', 's', 'o', 'l'), make_tag('f', 'i', 'n', 'a'), make_tag('f', 'i', 'n', '2'), make_tag('f', 'i', 'n', '3'),
 make_tag('m', 'e', 'd', 'i'), make_tag('m', 'e', 'd', '2'), make_tag('i', 'n', 'i', 't')};

// Modelador de una escritura, por su etiqueta OpenType y la escritura que se eligio en GSUB.
// El siriaco solo usa el del arabe si la fuente lo nombra (no con DFLT).
inline ShaperKind shaper_for(std::uint32_t script, std::uint32_t gsub_script) noexcept {
 if (script == make_tag('a', 'r', 'a', 'b')) return ShaperKind::arabic;
 if (script == make_tag('s', 'y', 'r', 'c'))
  return gsub_script != make_tag('D', 'F', 'L', 'T') ? ShaperKind::arabic : ShaperKind::standard;
 if (script == make_tag('t', 'h', 'a', 'i') || script == make_tag('l', 'a', 'o', ' ')) return ShaperKind::thai;
 if (script == make_tag('h', 'e', 'b', 'r')) return ShaperKind::hebrew;
 return ShaperKind::standard;
}

} // namespace plan_detail

// Plan para una escritura (`script_tags` en orden de preferencia, p. ej. {'latn'}) e idioma
// (vacio = por defecto) en direccion horizontal. Con `kerning` falso el rasgo kern no entra
// (como pedir kern=0): ni GPOS kern ni la tabla kern.
inline ShapePlan make_plan(const LayoutTables& tables, std::span<const std::uint32_t> script_tags,
                           std::span<const std::uint32_t> language_tags, bool rtl, bool kerning = true) {
 using namespace plan_detail;
 ShapePlan plan;
 plan.rtl = rtl;
 plan.script_direction = script_tags.empty() ? std::uint8_t(1) : script_direction_of(script_tags[0]);
 const std::uint32_t script = script_tags.empty() ? 0u : script_tags[0];

 // Sistema de idioma de cada tabla: hace falta antes de las funciones para elegir el
 // modelador y para las preguntas de este sobre la fuente.
 View langsys[2];
 unsigned required_index[2] = {no_feature, no_feature};
 std::uint32_t required_tag[2] = {0, 0};
 unsigned required_stage[2] = {0, 0};
 for (int t = 0; t < 2; ++t) {
  const View table = tables.table(t);
  const LangSysChoice choice = choose_langsys(table, script_tags, language_tags);
  langsys[t] = choice.langsys;
  plan.chosen_script[t] = choice.chosen_script;
  required_index[t] = required_feature(langsys[t]);
  if (required_index[t] != no_feature) required_tag[t] = feature_tag(table, required_index[t]);
 }
 auto has_feature = [&](std::uint32_t tag) {
  unsigned f;
  for (int t = 0; t < 2; ++t) if (langsys_feature(tables.table(t), langsys[t], tag, f)) return true;
  return false;
 };
 plan.shaper = shaper_for(script, plan.chosen_script[0]);

 std::vector<FeatureInfo> infos;
 bool simple = true;
 unsigned current_stage[2] = {0, 0};
 auto add = [&](std::uint32_t tag, unsigned flags, unsigned value) {
  infos.push_back({tag, value, flags, (flags & f_global) ? value : 0u, {current_stage[0], current_stage[1]}});
 };
 auto enable = [&](std::uint32_t tag, unsigned flags = 0, unsigned value = 1) { add(tag, flags | f_global, value); };
 auto gsub_pause = [&] { current_stage[0]++; };

 enable(make_tag('r', 'v', 'r', 'n'));
 gsub_pause();
 if (!rtl) {
  enable(make_tag('l', 't', 'r', 'a'));
  enable(make_tag('l', 't', 'r', 'm'));
 } else {
  enable(make_tag('r', 't', 'l', 'a'));
  add(make_tag('r', 't', 'l', 'm'), 0, 1);
 }
 add(make_tag('f', 'r', 'a', 'c'), 0, 1);
 add(make_tag('n', 'u', 'm', 'r'), 0, 1);
 add(make_tag('d', 'n', 'o', 'm'), 0, 1);
 enable(make_tag('r', 'a', 'n', 'd'), f_random, 255);
 enable(make_tag('H', 'a', 'r', 'f'));
 enable(make_tag('H', 'A', 'R', 'F'));
 if (plan.shaper == ShaperKind::arabic) {
  // Orden de la especificacion arabe, con pausas entre casi todas las funciones.
  simple = false;
  enable(make_tag('s', 't', 'c', 'h'));
  gsub_pause();
  enable(make_tag('c', 'c', 'm', 'p'), f_manual_zwj);
  enable(make_tag('l', 'o', 'c', 'l'), f_manual_zwj);
  gsub_pause();
  for (const std::uint32_t tag : arabic_feature_tags) {
   const bool syriac = (tag & 0xFF) == '2' || (tag & 0xFF) == '3';
   add(tag, f_manual_zwj | (script == make_tag('a', 'r', 'a', 'b') && !syriac ? f_has_fallback : 0u), 1);
   gsub_pause();
  }
  gsub_pause();
  enable(make_tag('r', 'l', 'i', 'g'), f_manual_zwj | f_has_fallback);
  if (script == make_tag('a', 'r', 'a', 'b')) gsub_pause();
  enable(make_tag('c', 'a', 'l', 't'), f_manual_zwj);
  if (!has_feature(make_tag('r', 'c', 'l', 't'))) gsub_pause();
  enable(make_tag('l', 'i', 'g', 'a'), f_manual_zwj);
  enable(make_tag('c', 'l', 'i', 'g'), f_manual_zwj);
  enable(make_tag('m', 's', 'e', 't'), f_manual_zwj);
 }
 enable(make_tag('B', 'u', 'z', 'z'));
 enable(make_tag('B', 'U', 'Z', 'Z'));
 add(make_tag('a', 'b', 'v', 'm'), f_global, 1);
 add(make_tag('b', 'l', 'w', 'm'), f_global, 1);
 add(make_tag('c', 'c', 'm', 'p'), f_global, 1);
 add(make_tag('l', 'o', 'c', 'l'), f_global, 1);
 add(make_tag('m', 'a', 'r', 'k'), f_global_manual_joiners, 1);
 add(make_tag('m', 'k', 'm', 'k'), f_global_manual_joiners, 1);
 add(make_tag('r', 'l', 'i', 'g'), f_global, 1);
 add(make_tag('c', 'a', 'l', 't'), f_global, 1);
 add(make_tag('c', 'l', 'i', 'g'), f_global, 1);
 add(make_tag('c', 'u', 'r', 's'), f_global, 1);
 add(make_tag('d', 'i', 's', 't'), f_global, 1);
 if (kerning) add(make_tag('k', 'e', 'r', 'n'), f_global | f_has_fallback, 1);
 add(make_tag('l', 'i', 'g', 'a'), f_global, 1);
 add(make_tag('r', 'c', 'l', 't'), f_global, 1);

 // Con un modelador que anade funciones, se ordenan por etiqueta (estable) y se unen las
 // repetidas: la etapa es la menor y las banderas son las de la primera, mas global y
 // reserva de cualquiera.
 if (!infos.empty()) {
  if (!simple)
   std::stable_sort(infos.begin(), infos.end(), [](const FeatureInfo& a, const FeatureInfo& b) { return a.tag < b.tag; });
  std::size_t j = 0;
  for (std::size_t i = 1; i < infos.size(); ++i) {
   if (infos[i].tag != infos[j].tag) { infos[++j] = infos[i]; continue; }
   FeatureInfo& f = infos[j];
   if (infos[i].flags & f_global) {
    f.flags |= f_global;
    f.max_value = infos[i].max_value;
    f.default_value = infos[i].default_value;
   } else {
    f.flags &= ~unsigned(f_global);
    f.max_value = std::max(f.max_value, infos[i].max_value);
   }
   f.flags |= infos[i].flags & f_has_fallback;
   f.stage[0] = std::min(f.stage[0], infos[i].stage[0]);
   f.stage[1] = std::min(f.stage[1], infos[i].stage[1]);
  }
  infos.resize(j + 1);
 }

 const std::uint32_t global_bit_shift = 31, global_bit_mask = 1u << 31;
 plan.global_mask = global_bit_mask;

 std::vector<FeatureMap> features;
 unsigned next_bit = 4;
 for (const FeatureInfo& info : infos) {
  const unsigned bits_needed = (info.flags & f_global) && info.max_value == 1 ? 0u : std::min(8u, bit_storage(info.max_value));
  if (!info.max_value || next_bit + bits_needed >= global_bit_shift) continue;
  bool found = false;
  unsigned index[2];
  for (int t = 0; t < 2; ++t) {
   if (required_tag[t] == info.tag) required_stage[t] = info.stage[t];
   unsigned f;
   if (langsys_feature(tables.table(t), langsys[t], info.tag, f)) { index[t] = f; found = true; }
   else index[t] = no_feature;
  }
  if (!found && !(info.flags & f_has_fallback)) continue;
  FeatureMap m{};
  m.tag = info.tag;
  m.index[0] = index[0]; m.index[1] = index[1];
  m.stage[0] = info.stage[0]; m.stage[1] = info.stage[1];
  m.auto_zwnj = !(info.flags & f_manual_zwnj);
  m.auto_zwj = !(info.flags & f_manual_zwj);
  m.random = info.flags & f_random;
  if ((info.flags & f_global) && info.max_value == 1) {
   m.shift = global_bit_shift;
   m.mask = global_bit_mask;
  } else {
   m.shift = next_bit;
   m.mask = (1u << (next_bit + bits_needed)) - (1u << next_bit);
   next_bit += bits_needed;
   plan.global_mask |= (info.default_value << m.shift) & m.mask;
  }
  m.one_mask = (1u << m.shift) & m.mask;
  features.push_back(m);
 }
 std::stable_sort(features.begin(), features.end(), [](const FeatureMap& a, const FeatureMap& b) { return a.tag < b.tag; });

 current_stage[0]++; // pausas finales
 current_stage[1]++;

 unsigned stch_stage = UINT_MAX;
 for (const FeatureMap& f : features)
  if (f.tag == make_tag('s', 't', 'c', 'h') && plan.shaper == ShaperKind::arabic) stch_stage = f.stage[0];

 std::vector<unsigned> indices;
 for (int t = 0; t < 2; ++t) {
  const View table = tables.table(t);
  auto& lookups = plan.lookups[t];
  auto add_lookups = [&](unsigned feature_index, std::uint32_t mask, bool auto_zwnj, bool auto_zwj, bool random) {
   if (feature_index == no_feature) return;
   indices.clear();
   feature_lookups(table, feature_index, indices);
   for (unsigned l : indices) lookups.push_back({l, mask, auto_zwnj, auto_zwj, random, false});
  };
  std::size_t last = 0;
  for (unsigned stage = 0; stage < current_stage[t]; ++stage) {
   if (required_index[t] != no_feature && required_stage[t] == stage)
    add_lookups(required_index[t], global_bit_mask, true, true, false);
   for (const FeatureMap& f : features)
    if (f.stage[t] == stage) add_lookups(f.index[t], f.mask, f.auto_zwnj, f.auto_zwj, f.random);
   if (last + 1 < lookups.size()) {
    std::stable_sort(lookups.begin() + std::ptrdiff_t(last), lookups.end(),
                     [](const PlanLookup& a, const PlanLookup& b) { return a.index < b.index; });
    std::size_t j = last;
    for (std::size_t i = j + 1; i < lookups.size(); ++i) {
     if (lookups[i].index != lookups[j].index) lookups[++j] = lookups[i];
     else {
      lookups[j].mask |= lookups[i].mask;
      lookups[j].auto_zwnj = lookups[j].auto_zwnj && lookups[i].auto_zwnj;
      lookups[j].auto_zwj = lookups[j].auto_zwj && lookups[i].auto_zwj;
     }
    }
    lookups.resize(j + 1);
   }
   last = lookups.size();
   if (t == 0 && stage == stch_stage) plan.stch_lookup_end = last;
  }
 }

 auto find = [&](std::uint32_t tag) -> const FeatureMap* {
  for (const FeatureMap& f : features) if (f.tag == tag) return &f;
  return nullptr;
 };
 auto one_mask = [&](std::uint32_t tag) { const FeatureMap* f = find(tag); return f ? f->one_mask : 0u; };
 plan.frac_mask = one_mask(make_tag('f', 'r', 'a', 'c'));
 plan.numr_mask = one_mask(make_tag('n', 'u', 'm', 'r'));
 plan.dnom_mask = one_mask(make_tag('d', 'n', 'o', 'm'));
 plan.has_frac = plan.frac_mask || (plan.numr_mask && plan.dnom_mask);
 plan.rtlm_mask = one_mask(make_tag('r', 't', 'l', 'm'));
 const FeatureMap* kern = find(make_tag('k', 'e', 'r', 'n'));
 plan.kern_mask = kern ? kern->mask : 0;
 plan.requested_kerning = plan.kern_mask != 0;
 const bool has_gpos_kern = kern && kern->index[1] != no_feature;
 plan.fallback_glyph_classes = !tables.has_glyph_classes();
 // El hebreo solo usa GPOS si la fuente tiene la escritura 'hebr' en esa tabla; el tailandes
 // no tiene posicionamiento de reserva (ni tabla kern ni marcas por clase).
 const bool disable_gpos = plan.shaper == ShaperKind::hebrew && plan.chosen_script[1] != make_tag('h', 'e', 'b', 'r');
 const bool fallback_position = plan.shaper != ShaperKind::thai;
 plan.apply_gpos = !disable_gpos && tables.has_gpos();
 if (!has_gpos_kern || !plan.apply_gpos)
  if (tables.has_kerning()) plan.apply_kern = fallback_position;
 plan.zero_marks = !plan.apply_kern || !tables.has_machine_kerning();
 plan.has_gpos_mark = one_mask(make_tag('m', 'a', 'r', 'k')) != 0;
 plan.adjust_mark_positioning_when_zeroing = !plan.apply_gpos && (!plan.apply_kern || !tables.has_cross_kerning());
 plan.fallback_mark_positioning = plan.adjust_mark_positioning_when_zeroing && fallback_position;
 plan.has_stch = plan.shaper == ShaperKind::arabic && one_mask(make_tag('s', 't', 'c', 'h')) != 0;
 if (!plan.has_stch) plan.stch_lookup_end = SIZE_MAX;
 if (plan.shaper == ShaperKind::arabic) {
  bool fallback = script == make_tag('a', 'r', 'a', 'b');
  for (int a = 0; a < 7; ++a) {
   const FeatureMap* f = find(arabic_feature_tags[a]);
   plan.arabic_masks[a] = f ? f->one_mask : 0u;
   const bool syriac = a == 2 || a == 3 || a == 5;
   if (!syriac && (!f || f->index[0] != no_feature || f->index[1] != no_feature)) fallback = false;
  }
  plan.arabic_fallback = fallback;
 }
 return plan;
}

namespace shape_detail {

inline bool is_regional_indicator(std::uint32_t u) noexcept { return u >= 0x1F1E6 && u <= 0x1F1FF; }

// Propiedades Unicode de un glifo, igual que la referencia.
inline void set_unicode_props(GlyphInfo& info, Buffer& buffer) {
 const std::uint32_t u = info.codepoint;
 const unsigned gc = general_category(u);
 unsigned props = gc;
 if (u >= 0x80) {
  if (is_default_ignorable(u)) {
   buffer.flags.default_ignorables = true;
   props |= up_ignorable;
   if (u == 0x200C) props |= up_cf_zwnj;
   else if (u == 0x200D) props |= up_cf_zwj;
   else if ((u >= 0x180B && u <= 0x180D) || u == 0x180F) props |= up_hidden;
   else if (u >= 0xE0020 && u <= 0xE007F) props |= up_hidden;
   else if (u == 0x034F) { buffer.flags.cgj = true; props |= up_hidden; }
  }
  if (is_mark_category(gc)) {
   buffer.flags.continuations = true;
   props |= up_continuation;
   props |= unsigned(modified_combining_class(u)) << 8;
  }
 }
 info.uprops = std::uint16_t(props);
}

inline void set_continuation(GlyphInfo& info, Buffer& buffer) {
 buffer.flags.continuations = true;
 info.uprops |= up_continuation;
}

struct Context {
 const LayoutTables& tables;
 const GlyphSource& font;
 const ShapePlan& plan;
 Buffer& buffer;
 bool rtl{}; // direccion del bufer mientras se modela (la propia de la escritura)
 bool has_fraction_slash{};
 bool has_space_fallback{};

 bool nominal(std::uint32_t u, std::uint32_t& g) const {
  g = 0;
  return font.nominal_glyph(u, g) && g != 0;
 }
 bool has_glyph(std::uint32_t u) const { std::uint32_t g; return nominal(u, g); }
};

inline void set_props_all(Context& c) {
 Buffer& b = c.buffer;
 for (unsigned i = 0; i < b.len; ++i) {
  GlyphInfo& info = b.info[i];
  info.mask = c.plan.global_mask;
  set_unicode_props(info, b);
  if (info.codepoint < 0x80) continue;
  const unsigned gc = gc_of(info);
  if (gc == gc_Ll || gc == gc_Lu || gc == gc_Lt || gc == gc_Lo || gc == gc_Zs) continue;
  if (gc == gc_Sk && info.codepoint >= 0x1F3FB && info.codepoint <= 0x1F3FF) {
   set_continuation(info, b);
  } else if (i && is_regional_indicator(info.codepoint)) {
   if (is_regional_indicator(b.info[i - 1].codepoint) && !is_continuation(b.info[i - 1])) set_continuation(info, b);
  } else if (is_zwj(info)) {
   set_continuation(info, b);
   if (i + 1 < b.len && is_extended_pictographic(b.info[i + 1].codepoint)) {
    i++;
    b.info[i].mask = c.plan.global_mask;
    set_unicode_props(b.info[i], b);
    set_continuation(b.info[i], b);
   }
  } else if ((info.codepoint >= 0xFF9E && info.codepoint <= 0xFF9F) || (info.codepoint >= 0xE0020 && info.codepoint <= 0xE007F)) {
   set_continuation(info, b);
  } else if (info.codepoint == 0x2044) {
   c.has_fraction_slash = true;
  }
 }
}

// Si la escritura se escribe en el otro sentido (latin en un tramo RTL), se invierten los grafemas
// y se modela en su sentido propio; los numeros (o indicadores regionales) sin letras en un tramo
// LTR de escritura RTL se tratan como LTR.
inline void ensure_native_direction(Context& c) {
 Buffer& b = c.buffer;
 std::uint8_t dir = c.plan.script_direction;
 if (dir == 2 && !c.rtl) {
  bool number = false, letter = false, ri = false;
  for (unsigned i = 0; i < b.len; ++i) {
   const unsigned gc = gc_of(b.info[i]);
   if (gc >= gc_Ll && gc <= gc_Lu) { letter = true; break; }
   if (gc == gc_Nd) number = true;
   else if (is_regional_indicator(b.info[i].codepoint)) ri = true;
  }
  if ((number || ri) && !letter) dir = 1;
 }
 if (dir == 0 || (dir == 2) == c.rtl) return;
 if (b.len) {
  unsigned start = 0;
  for (unsigned i = 1; i < b.len; ++i)
   if (!is_continuation(b.info[i])) { b.reverse_range(start, i); start = i; }
  b.reverse_range(start, b.len);
  b.reverse();
 }
 c.rtl = !c.rtl;
}

inline void form_clusters(Buffer& b) {
 if (!b.flags.continuations) return;
 unsigned start = 0;
 while (start < b.len) {
  unsigned end = start;
  while (++end < b.len && is_continuation(b.info[end])) {}
  b.merge_clusters(start, end);
  start = end;
 }
}

inline void rotate_chars(Context& c) {
 if (!c.plan.rtl) return;
 Buffer& b = c.buffer;
 for (unsigned i = 0; i < b.len; ++i) {
  const std::uint32_t m = std::uint32_t(bidi::mirror_of(char32_t(b.info[i].codepoint)));
  if (m != b.info[i].codepoint && c.has_glyph(m)) b.info[i].codepoint = m;
  else b.info[i].mask |= c.plan.rtlm_mask;
 }
}

// --- Normalizacion (descomponer, reordenar marcas, recomponer) ---

inline void next_char(Buffer& b, std::uint32_t glyph) {
 b.cur().glyph_index = glyph;
 b.next_glyph();
}

inline void output_char(Buffer& b, std::uint32_t unichar, std::uint32_t glyph) {
 b.cur().glyph_index = glyph;
 b.output_glyph(unichar);
 set_unicode_props(b.prev(), b);
}

inline unsigned decompose_rec(Context& c, bool shortest, std::uint32_t ab) {
 Buffer& b = c.buffer;
 std::uint32_t a = 0, bb = 0, a_glyph = 0, b_glyph = 0;
 if (!decompose(ab, a, bb) || (bb && !c.nominal(bb, b_glyph))) return 0;
 const bool has_a = c.nominal(a, a_glyph);
 if (shortest && has_a) {
  output_char(b, a, a_glyph);
  if (bb) { output_char(b, bb, b_glyph); return 2; }
  return 1;
 }
 if (const unsigned ret = decompose_rec(c, shortest, a)) {
  if (bb) { output_char(b, bb, b_glyph); return ret + 1; }
  return ret;
 }
 if (has_a) {
  output_char(b, a, a_glyph);
  if (bb) { output_char(b, bb, b_glyph); return 2; }
  return 1;
 }
 return 0;
}

inline void decompose_current_character(Context& c, bool shortest) {
 Buffer& b = c.buffer;
 const std::uint32_t u = b.cur().codepoint;
 std::uint32_t glyph = 0;
 if (shortest && c.nominal(u, glyph)) { next_char(b, glyph); return; }
 if (decompose_rec(c, shortest, u)) { b.skip_glyph(); return; }
 if (!shortest && c.nominal(u, glyph)) { next_char(b, glyph); return; }
 if (is_unicode_space(b.cur())) {
  std::uint32_t space_glyph;
  const SpaceType type = space_fallback_type(u);
  if (type != not_space && c.nominal(0x20, space_glyph)) {
   set_space_fallback(b.cur(), type);
   next_char(b, space_glyph);
   c.has_space_fallback = true;
   return;
  }
 }
 if (u == 0x2011) {
  std::uint32_t other;
  if (c.nominal(0x2010, other)) { next_char(b, other); return; }
 }
 next_char(b, 0);
}

inline void set_glyph(Context& c, GlyphInfo& info) {
 std::uint32_t g;
 info.glyph_index = c.nominal(info.codepoint, g) ? g : 0;
}

inline void set_variation_selector(GlyphInfo& info) {
 set_general_category(info, gc_Cf);
 info.uprops |= up_cf_vs;
}

inline void handle_variation_selector_cluster(Context& c, unsigned end) {
 Buffer& b = c.buffer;
 while (b.idx + 1 < end && b.successful) {
  if (is_variation_selector(b.cur(1).codepoint)) {
   std::uint32_t g = 0;
   if (c.font.variation_glyph(b.cur().codepoint, b.cur(1).codepoint, g) && g) {
    b.cur().glyph_index = g;
    const std::uint32_t unicode = b.cur().codepoint;
    b.replace_glyphs(2, 1, &unicode);
   } else {
    set_glyph(c, b.cur());
    b.next_glyph();
    set_variation_selector(b.cur());
    set_glyph(c, b.cur());
    b.next_glyph();
   }
   while (b.idx < end && b.successful && is_variation_selector(b.cur().codepoint)) {
    set_glyph(c, b.cur());
    b.next_glyph();
   }
  } else {
   set_glyph(c, b.cur());
   b.next_glyph();
  }
 }
 if (b.idx < end) {
  set_glyph(c, b.cur());
  b.next_glyph();
 }
}

inline void decompose_multi_char_cluster(Context& c, unsigned end, bool short_circuit) {
 Buffer& b = c.buffer;
 for (unsigned i = b.idx; i < end && b.successful; ++i)
  if (is_variation_selector(b.info[i].codepoint)) { handle_variation_selector_cluster(c, end); return; }
 while (b.idx < end && b.successful) decompose_current_character(c, short_circuit);
}

// Composicion del hebreo: si la normal no compone y la fuente no coloca marcas con GPOS,
// usa las formas de presentacion que la normalizacion excluye (fuentes antiguas).
inline bool compose_hebrew(bool has_gpos_mark, std::uint32_t a, std::uint32_t b, std::uint32_t& ab) noexcept {
 if (compose(a, b, ab)) return true;
 if (has_gpos_mark) return false;
 static constexpr std::uint16_t dagesh_forms[0x05EA - 0x05D0 + 1] = {
  0xFB30, 0xFB31, 0xFB32, 0xFB33, 0xFB34, 0xFB35, 0xFB36, 0x0000, 0xFB38, 0xFB39, 0xFB3A, 0xFB3B, 0xFB3C, 0x0000,
  0xFB3E, 0x0000, 0xFB40, 0xFB41, 0x0000, 0xFB43, 0xFB44, 0x0000, 0xFB46, 0xFB47, 0xFB48, 0xFB49, 0xFB4A};
 std::uint32_t r = 0;
 switch (b) {
  case 0x05B4: if (a == 0x05D9) r = 0xFB1D; break;                                       // hiriq
  case 0x05B7: r = a == 0x05F2 ? 0xFB1F : a == 0x05D0 ? 0xFB2E : 0; break;              // patah
  case 0x05B8: if (a == 0x05D0) r = 0xFB2F; break;                                       // qamats
  case 0x05B9: if (a == 0x05D5) r = 0xFB4B; break;                                       // holam
  case 0x05BC:                                                                           // dagesh
   if (a >= 0x05D0 && a <= 0x05EA) r = dagesh_forms[a - 0x05D0];
   else if (a == 0xFB2A) r = 0xFB2C;
   else if (a == 0xFB2B) r = 0xFB2D;
   break;
  case 0x05BF: r = a == 0x05D1 ? 0xFB4C : a == 0x05DB ? 0xFB4D : a == 0x05E4 ? 0xFB4E : 0; break; // rafe
  case 0x05C1: r = a == 0x05E9 ? 0xFB2A : a == 0xFB49 ? 0xFB2C : 0; break;              // punto de shin
  case 0x05C2: r = a == 0x05E9 ? 0xFB2B : a == 0xFB49 ? 0xFB2D : 0; break;              // punto de sin
  default: break;
 }
 if (!r) return false;
 ab = r;
 return true;
}

inline bool compose_for(const Context& c, std::uint32_t a, std::uint32_t b, std::uint32_t& ab) noexcept {
 if (c.plan.shaper == ShaperKind::hebrew) return compose_hebrew(c.plan.has_gpos_mark, a, b, ab);
 return compose(a, b, ab);
}

// Hebreo: patah o qamats seguido de sheva o hiriq y de meteg o una marca inferior; el
// segundo par se intercambia para que el meteg quede junto a la vocal.
inline void reorder_marks_hebrew(Buffer& b, unsigned start, unsigned end) {
 for (unsigned i = start + 2; i < end; ++i) {
  const unsigned c0 = modified_cc(b.info[i - 2]), c1 = modified_cc(b.info[i - 1]), c2 = modified_cc(b.info[i]);
  if ((c0 == 20 || c0 == 21) && (c1 == 22 || c1 == 23) && (c2 == 25 || c2 == 220)) {
   b.merge_clusters(i - 1, i + 1);
   std::swap(b.info[i - 1], b.info[i]);
   break;
  }
 }
}

// Arabe: las marcas modificadoras (hamza arriba o abajo y otras) pasan delante de las demas
// de su misma clase (220 o 230), y las adelantadas se renumeran a 25 o 26 para que la
// secuencia siga ordenada.
inline bool is_arabic_modifier_mark(std::uint32_t u) noexcept {
 switch (u) {
  case 0x0654: case 0x0655: case 0x0658: case 0x06DC: case 0x06E3: case 0x06E7: case 0x06E8: case 0x08CA:
  case 0x08CB: case 0x08CD: case 0x08CE: case 0x08CF: case 0x08D3: case 0x08F3: return true;
  default: return false;
 }
}

inline void reorder_marks_arabic(Buffer& b, unsigned start, unsigned end) {
 unsigned i = start;
 for (unsigned cc = 220; cc <= 230; cc += 10) {
  while (i < end && modified_cc(b.info[i]) < cc) i++;
  if (i == end) break;
  if (modified_cc(b.info[i]) > cc) continue;
  unsigned j = i;
  while (j < end && modified_cc(b.info[j]) == cc && is_arabic_modifier_mark(b.info[j].codepoint)) j++;
  if (i == j) continue;
  b.merge_clusters(start, j);
  std::rotate(b.info.begin() + std::ptrdiff_t(start), b.info.begin() + std::ptrdiff_t(i), b.info.begin() + std::ptrdiff_t(j));
  const unsigned new_start = start + j - i;
  const unsigned new_cc = cc == 220 ? 25u : 26u;
  for (; start < new_start; ++start) set_modified_cc(b.info[start], new_cc);
  i = j;
 }
}

inline void normalize(Context& c) {
 Buffer& b = c.buffer;
 if (!b.len) return;
 const bool might_short_circuit = true, always_short_circuit = false;
 bool all_simple = true;
 b.clear_output();
 unsigned count = b.len;
 b.idx = 0;
 do {
  unsigned end;
  for (end = b.idx + 1; end < count; ++end)
   if (is_unicode_mark(b.info[end])) break;
  if (end < count) end--;
  if (might_short_circuit) {
   unsigned done = 0;
   for (unsigned i = b.idx; i < end; ++i) {
    std::uint32_t g;
    if (!c.nominal(b.info[i].codepoint, g)) break;
    b.info[i].glyph_index = g;
    done++;
   }
   if (!b.next_glyphs(done)) break;
  }
  while (b.idx < end && b.successful) decompose_current_character(c, might_short_circuit);
  if (b.idx == count || !b.successful) break;
  all_simple = false;
  for (end = b.idx + 1; end < count; ++end)
   if (!is_unicode_mark(b.info[end])) break;
  decompose_multi_char_cluster(c, end, always_short_circuit);
 } while (b.idx < count && b.successful);
 b.sync();

 if (!all_simple) {
  count = b.len;
  for (unsigned i = 0; i < count; ++i) {
   if (modified_cc(b.info[i]) == 0) continue;
   unsigned end;
   for (end = i + 1; end < count; ++end)
    if (modified_cc(b.info[end]) == 0) break;
   if (end - i > 32) { i = end; continue; }
   b.sort_by_combining_class(i, end);
   if (c.plan.shaper == ShaperKind::arabic) reorder_marks_arabic(b, i, end);
   else if (c.plan.shaper == ShaperKind::hebrew) reorder_marks_hebrew(b, i, end);
   i = end;
  }
 }
 if (b.flags.cgj) {
  for (unsigned i = 1; i + 1 < b.len; ++i)
   if (b.info[i].codepoint == 0x034F &&
       (modified_cc(b.info[i + 1]) == 0 || modified_cc(b.info[i - 1]) <= modified_cc(b.info[i + 1])))
    b.info[i].uprops &= std::uint16_t(~up_hidden);
 }

 if (!all_simple && b.successful) {
  b.clear_output();
  count = b.len;
  unsigned starter = 0;
  b.next_glyph();
  while (b.idx < count) {
   std::uint32_t composed, glyph;
   if (is_unicode_mark(b.cur())) {
    if ((starter == b.out_len - 1 || modified_cc(b.prev()) < modified_cc(b.cur())) &&
        compose_for(c, b.out[starter].codepoint, b.cur().codepoint, composed) && c.nominal(composed, glyph)) {
     if (!b.next_glyph()) break;
     b.merge_out_clusters(starter, b.out_len);
     b.out_len--;
     b.out[starter].codepoint = composed;
     b.out[starter].glyph_index = glyph;
     set_unicode_props(b.out[starter], b);
     continue;
    }
   }
   if (!b.next_glyph()) break;
   if (modified_cc(b.prev()) == 0) starter = b.out_len - 1;
  }
  b.sync();
 }
}

inline void setup_masks_fraction(Context& c) {
 if (!c.has_fraction_slash || !c.plan.has_frac) return;
 Buffer& b = c.buffer;
 const ShapePlan& p = c.plan;
 const std::uint32_t pre_mask = !c.rtl ? (p.numr_mask | p.frac_mask) : (p.frac_mask | p.dnom_mask);
 const std::uint32_t post_mask = !c.rtl ? (p.frac_mask | p.dnom_mask) : (p.numr_mask | p.frac_mask);
 for (unsigned i = 0; i < b.len; ++i) {
  if (b.info[i].codepoint != 0x2044) continue;
  unsigned start = i, end = i + 1;
  while (start && gc_of(b.info[start - 1]) == gc_Nd) start--;
  while (end < b.len && gc_of(b.info[end]) == gc_Nd) end++;
  if (start == i || end == i + 1) continue;
  for (unsigned j = start; j < i; ++j) b.info[j].mask |= pre_mask;
  b.info[i].mask |= p.frac_mask;
  for (unsigned j = i + 1; j < end; ++j) b.info[j].mask |= post_mask;
  i = end - 1;
 }
}

inline std::int32_t clamp32(std::int64_t v) noexcept {
 return std::int32_t(std::clamp<std::int64_t>(v, INT32_MIN, INT32_MAX));
}
inline std::int32_t sat_add(std::int32_t a, std::int32_t b) noexcept { return clamp32(std::int64_t(a) + b); }
inline std::int32_t sat_sub(std::int32_t a, std::int32_t b) noexcept { return clamp32(std::int64_t(a) - b); }

// Formas de union del arabe y el siriaco: una maquina de estados sobre el tipo de union de
// cada caracter decide su forma (aislada, final, media, inicial y las del siriaco) y le pone
// la mascara de esa funcion. Los transparentes (marcas) no cuentan.
inline unsigned arabic_joining_type(const GlyphInfo& info) noexcept {
 const unsigned j = joining_entry_of(info.codepoint);
 if (j != 7) return j;
 const unsigned gc = gc_of(info);
 return gc == gc_Mn || gc == gc_Me || gc == gc_Cf ? 6u : 0u;
}

inline void setup_masks_arabic(Context& c) {
 enum : std::uint8_t { ISOL, FINA, FIN2, FIN3, MEDI, MED2, INIT, NONE };
 struct Entry { std::uint8_t prev_action, curr_action, next_state; };
 static constexpr Entry table[7][6] = {
  {{NONE, NONE, 0}, {NONE, ISOL, 2}, {NONE, ISOL, 1}, {NONE, ISOL, 2}, {NONE, ISOL, 1}, {NONE, ISOL, 6}},
  {{NONE, NONE, 0}, {NONE, ISOL, 2}, {NONE, ISOL, 1}, {NONE, ISOL, 2}, {NONE, FIN2, 5}, {NONE, ISOL, 6}},
  {{NONE, NONE, 0}, {NONE, ISOL, 2}, {INIT, FINA, 1}, {INIT, FINA, 3}, {INIT, FINA, 4}, {INIT, FINA, 6}},
  {{NONE, NONE, 0}, {NONE, ISOL, 2}, {MEDI, FINA, 1}, {MEDI, FINA, 3}, {MEDI, FINA, 4}, {MEDI, FINA, 6}},
  {{NONE, NONE, 0}, {NONE, ISOL, 2}, {MED2, ISOL, 1}, {MED2, ISOL, 2}, {MED2, FIN2, 5}, {MED2, ISOL, 6}},
  {{NONE, NONE, 0}, {NONE, ISOL, 2}, {ISOL, ISOL, 1}, {ISOL, ISOL, 2}, {ISOL, FIN2, 5}, {ISOL, ISOL, 6}},
  {{NONE, NONE, 0}, {NONE, ISOL, 2}, {NONE, ISOL, 1}, {NONE, ISOL, 2}, {NONE, FIN3, 5}, {NONE, ISOL, 6}}};
 Buffer& b = c.buffer;
 std::vector<std::uint8_t> action(b.len, NONE);
 unsigned prev = UINT_MAX, state = 0;
 for (unsigned i = 0; i < b.len; ++i) {
  const unsigned type = arabic_joining_type(b.info[i]);
  if (type == 6) continue;
  const Entry& e = table[state][type];
  if (e.prev_action != NONE && prev != UINT_MAX) action[prev] = e.prev_action;
  action[i] = e.curr_action;
  prev = i;
  state = e.next_state;
 }
 for (unsigned i = 0; i < b.len; ++i) {
  b.info[i].shaper_action = action[i];
  if (action[i] != NONE) b.info[i].mask |= c.plan.arabic_masks[action[i]];
 }
}

// Acciones de estiramiento ('stch'): piezas fijas y piezas que se repiten.
inline constexpr std::uint8_t stch_fixed = 8, stch_repeating = 9;

// Tras la etapa de 'stch': las piezas en que se multiplico un glifo son fijas (componente par)
// o repetibles (impar).
inline void record_stch(Context& c) {
 Buffer& b = c.buffer;
 for (unsigned i = 0; i < b.len; ++i)
  if (multiplied(b.info[i])) {
   b.info[i].shaper_action = lig_comp(b.info[i]) % 2 ? stch_repeating : stch_fixed;
   b.flags.arabic_stch = true;
  }
}

// Estira las piezas de 'stch' hasta cubrir la palabra que las precede (en orden logico):
// repite las piezas repetibles y reparte lo que sobra solapandolas un poco.
inline void apply_stch(Context& c) {
 Buffer& b = c.buffer;
 if (!b.flags.arabic_stch) return;
 const bool rtl = c.rtl;
 if (!rtl) b.reverse();
 auto is_stch = [](const GlyphInfo& g) { return g.shaper_action == stch_fixed || g.shaper_action == stch_repeating; };
 auto is_word = [](unsigned gc) {
  switch (gc) {
   case gc_Cn: case gc_Co: case gc_Lm: case gc_Lo: case gc_Mc: case gc_Me: case gc_Mn: case gc_Nd: case gc_Nl:
   case gc_No: case gc_Sc: case gc_Sk: case gc_Sm: case gc_So: return true;
   default: return false;
  }
 };
 constexpr unsigned stch_max_glyphs = 256;
 std::vector<std::int32_t> advance(b.len);
 std::vector<GlyphInfo> out_info;
 std::vector<GlyphPosition> out_pos;
 out_info.reserve(b.len);
 out_pos.reserve(b.len);
 for (unsigned i = b.len; i; i--) {
  if (!is_stch(b.info[i - 1])) {
   out_info.push_back(b.info[i - 1]);
   out_pos.push_back(b.pos[i - 1]);
   continue;
  }
  std::int32_t w_total = 0, w_fixed = 0, w_repeating = 0;
  int n_fixed = 0, n_repeating = 0;
  const unsigned end = i;
  while (i && is_stch(b.info[i - 1])) {
   i--;
   advance[i] = c.tables.h_advance(b.info[i].codepoint);
   if (b.info[i].shaper_action == stch_fixed) { w_fixed = sat_add(w_fixed, advance[i]); n_fixed++; }
   else { w_repeating = sat_add(w_repeating, advance[i]); n_repeating++; }
  }
  const unsigned start = i;
  unsigned context = i;
  while (context && !is_stch(b.info[context - 1]) &&
         (is_default_ignorable(b.info[context - 1]) || is_word(gc_of(b.info[context - 1])))) {
   context--;
   w_total = sat_add(w_total, b.pos[context].x_advance);
  }
  i++;
  unsigned n_copies = 0;
  const std::int64_t w_remaining_signed = std::int64_t(w_total) - w_fixed;
  const std::int64_t w_repeating_signed = w_repeating;
  std::int32_t w_remaining = sat_sub(w_total, w_fixed);
  if (w_remaining_signed > w_repeating_signed && w_repeating_signed > 0)
   n_copies = unsigned(w_remaining_signed / w_repeating_signed - 1);
  std::int32_t extra_repeat_overlap = 0;
  const std::int64_t shortfall = w_remaining_signed - w_repeating_signed * (std::int64_t(n_copies) + 1);
  if (shortfall > 0 && n_repeating > 0) {
   ++n_copies;
   const std::int64_t excess = (std::int64_t(n_copies) + 1) * w_repeating_signed - w_remaining_signed;
   if (excess > 0) {
    extra_repeat_overlap = clamp32(excess / (std::int64_t(n_copies) * n_repeating));
    w_remaining = 0;
   }
  }
  unsigned max_copies = 0;
  if (n_repeating > 0) {
   const unsigned base_glyphs = unsigned(n_fixed + n_repeating);
   if (base_glyphs < stch_max_glyphs) max_copies = (stch_max_glyphs - base_glyphs) / unsigned(n_repeating);
  }
  n_copies = std::min(n_copies, max_copies);
  if (!b.ensure(unsigned(out_info.size()) + i + (end - start) + n_copies * unsigned(n_repeating))) break;
  std::int32_t x_offset = w_remaining / 2;
  for (unsigned k = end; k > start; k--) {
   const std::int32_t width = advance[k - 1];
   const unsigned repeat = 1 + (b.info[k - 1].shaper_action == stch_repeating ? n_copies : 0u);
   b.pos[k - 1].x_advance = 0;
   for (unsigned n = 0; n < repeat; ++n) {
    if (rtl) {
     x_offset = sat_sub(x_offset, width);
     if (n > 0) x_offset = sat_add(x_offset, extra_repeat_overlap);
    }
    b.pos[k - 1].x_offset = x_offset;
    out_info.push_back(b.info[k - 1]);
    out_pos.push_back(b.pos[k - 1]);
    if (!rtl) {
     x_offset = sat_add(x_offset, width);
     if (n > 0) x_offset = sat_sub(x_offset, extra_repeat_overlap);
    }
   }
  }
 }
 if (b.successful) {
  std::reverse(out_info.begin(), out_info.end());
  std::reverse(out_pos.begin(), out_pos.end());
  b.info = std::move(out_info);
  b.pos = std::move(out_pos);
  b.len = unsigned(b.info.size());
 }
 if (!rtl) b.reverse();
}

// Tailandes y lao: SARA AM se descompone en NIKHAHIT y SARA AA, y el NIKHAHIT pasa delante de
// las marcas superiores que lo preceden.
inline void preprocess_text_thai(Buffer& b) {
 auto is_sara_am = [](std::uint32_t x) { return (x & ~0x80u) == 0x0E33; };
 auto is_above_base_mark = [](std::uint32_t x) {
  x &= ~0x80u;
  return (x >= 0x0E34 && x <= 0x0E37) || (x >= 0x0E47 && x <= 0x0E4E) || x == 0x0E31 || x == 0x0E3B;
 };
 b.clear_output();
 const unsigned count = b.len;
 for (b.idx = 0; b.idx < count;) {
  const std::uint32_t u = b.cur().codepoint;
  if (!is_sara_am(u)) {
   if (!b.next_glyph()) break;
   continue;
  }
  (void)b.output_glyph(u - 0x0E33 + 0x0E4D);
  set_continuation(b.prev(), b);
  if (!b.replace_glyph(u - 1)) break;
  const unsigned end = b.out_len;
  set_general_category(b.out[end - 2], gc_Mn);
  unsigned start = end - 2;
  while (start > 0 && is_above_base_mark(b.out[start - 1].codepoint)) start--;
  if (start + 2 < end) {
   b.merge_out_clusters(start, end);
   const GlyphInfo t = b.out[end - 2];
   std::move_backward(b.out.begin() + std::ptrdiff_t(start), b.out.begin() + std::ptrdiff_t(end - 2),
                      b.out.begin() + std::ptrdiff_t(end - 1));
   b.out[start] = t;
  }
  if (start) b.merge_out_clusters(start - 1, end);
 }
 b.sync();
}

// Aplica en orden los lookups del plan a todo el bufer.
inline void apply_lookups(Context& c, int table_index) {
 Buffer& b = c.buffer;
 const View table = c.tables.table(table_index);
 if (!table) return;
 const bool gpos = table_index == 1;
 ApplyContext ac(table_index, c.tables, b, true, !c.rtl);
 const auto& lookups = c.plan.lookups[table_index];
 const std::size_t stch_end = gpos ? SIZE_MAX : c.plan.stch_lookup_end;
 if (stch_end == 0) record_stch(c);
 for (std::size_t li = 0; li < lookups.size(); ++li) {
  if (li && li == stch_end) record_stch(c);
  const PlanLookup& pl = lookups[li];
  const LookupView l = lookup_at(table, pl.index, gpos);
  ac.set_lookup_mask(pl.mask);
  ac.auto_zwj = pl.auto_zwj;
  ac.auto_zwnj = pl.auto_zwnj;
  ac.random = pl.random;
  ac.per_syllable = pl.per_syllable;
  if (!b.len || !ac.lookup_mask) continue;
  ac.set_lookup_props(l.props);
  if (!l.valid()) continue;
  const bool reverse = !gpos && l.type == 8;
  if (!reverse) {
   if (!gpos) b.clear_output();
   b.idx = 0;
   while (b.idx < b.len && b.successful) {
    bool applied = false;
    if ((b.cur().mask & ac.lookup_mask) && ac.check_glyph_property(b.cur(), ac.lookup_props))
     applied = ac.apply_lookup_at_cursor(l);
    if (!applied) b.next_glyph();
   }
   if (!gpos) b.sync();
  } else {
   b.idx = b.len - 1;
   do {
    if ((b.cur().mask & ac.lookup_mask) && ac.check_glyph_property(b.cur(), ac.lookup_props))
     ac.apply_lookup_at_cursor(l);
    b.idx--;
   } while (int(b.idx) >= 0 && b.idx < b.len);
   b.idx = 0;
  }
 }
 if (stch_end != 0 && stch_end == lookups.size()) record_stch(c);
}

inline void apply_kern_table(Context& c) {
 Buffer& b = c.buffer;
 if (!c.plan.requested_kerning) return;
 bool seen_cross_stream = false;
 for (const LayoutTables::KernSubtable& st : c.tables.kern_subtables()) {
  if (st.variation || !st.horizontal || st.backwards) continue;
  if (!seen_cross_stream && st.cross_stream) {
   seen_cross_stream = true;
   for (unsigned i = 0; i < b.len; ++i) {
    b.pos[i].attach_type = attach_cursive;
    b.pos[i].attach_chain = std::int16_t(!c.rtl ? -1 : +1);
   }
  }
  const bool reverse = c.rtl;
  if (reverse) b.reverse();
  ApplyContext ac(1, c.tables, b, true, !c.rtl);
  ac.set_lookup_mask(c.plan.kern_mask);
  ac.set_lookup_props(lf_ignore_marks);
  auto& it = ac.iter_input;
  for (unsigned idx = 0; idx < b.len;) {
   if (!(b.info[idx].mask & c.plan.kern_mask)) { idx++; continue; }
   it.reset_fast(idx);
   unsigned unsafe_to;
   if (!it.next(&unsafe_to)) { idx = unsafe_to; continue; }
   const unsigned i = idx, j = it.idx;
   const std::int32_t kern = LayoutTables::kern_pair(st, b.info[i].codepoint, b.info[j].codepoint);
   if (kern) {
    if (st.cross_stream) {
     b.pos[j].y_offset = kern;
     b.flags.gpos_attachment = true;
    } else {
     const std::int32_t kern1 = kern >> 1, kern2 = kern - kern1;
     b.pos[i].x_advance += kern1;
     b.pos[j].x_advance += kern2;
     b.pos[j].x_offset += kern2;
    }
   }
   idx = it.idx;
  }
  if (reverse) b.reverse();
 }
}

inline void fallback_spaces(Context& c) {
 Buffer& b = c.buffer;
 const std::int32_t upem = std::int32_t(c.tables.units_per_em());
 for (unsigned i = 0; i < b.len; ++i) {
  if (!is_unicode_space(b.info[i]) || ligated(b.info[i])) continue;
  const unsigned type = space_fallback(b.info[i]);
  GlyphPosition& p = b.pos[i];
  switch (type) {
   case not_space: case space_plain: break;
   case space_em: case space_em_2: case space_em_3: case space_em_4: case space_em_5: case space_em_6: case space_em_16:
    p.x_advance = (upem + std::int32_t(type) / 2) / std::int32_t(type);
    break;
   case space_4_em_18: p.x_advance = std::int32_t(std::int64_t(upem) * 4 / 18); break;
   case space_figure:
    for (std::uint32_t u = '0'; u <= '9'; ++u) {
     std::uint32_t g;
     if (c.nominal(u, g)) { p.x_advance = c.tables.h_advance(g); break; }
    }
    break;
   case space_punctuation: {
    std::uint32_t g;
    if (c.nominal('.', g) || c.nominal(',', g)) p.x_advance = c.tables.h_advance(g);
    break;
   }
   case space_narrow: p.x_advance /= 2; break;
   default: break;
  }
 }
}


// --- Colocacion de marcas sin GPOS (por clase combinante y cajas de los glifos) ---

namespace cc {
enum : unsigned {
 attached_below_left = 200, attached_below = 202, attached_above = 214, attached_above_right = 216,
 below_left = 218, below = 220, below_right = 222, above_left = 228, above = 230, above_right = 232,
 double_below = 233, double_above = 234,
};
}

inline unsigned recategorize_combining_class(std::uint32_t u, unsigned klass) noexcept {
 if (klass >= 200) return klass;
 if ((u & ~0xFFu) == 0x0E00u) {
  if (klass == 0) {
   switch (u) {
    case 0x0E31: case 0x0E34: case 0x0E35: case 0x0E36: case 0x0E37: case 0x0E47: case 0x0E4C: case 0x0E4D:
    case 0x0E4E: klass = cc::above_right; break;
    case 0x0EB1: case 0x0EB4: case 0x0EB5: case 0x0EB6: case 0x0EB7: case 0x0EBB: case 0x0ECC:
    case 0x0ECD: klass = cc::above; break;
    case 0x0EBC: klass = cc::below; break;
    default: break;
   }
  } else if (u == 0x0E3A) {
   klass = cc::below_right;
  }
 }
 switch (klass) {
  // Hebreo (valores de clase modificada).
  case 22: case 15: case 16: case 17: case 23: case 18: case 19: case 20: case 21: case 24: case 25:
   return cc::below;
  case 13: return cc::attached_above;
  case 10: return cc::above_right;
  case 11: case 14: return cc::above_left;
  case 26: return cc::above;
  case 12: break;
  // Arabe y siriaco.
  case 28: case 29: case 31: case 32: case 27: case 34: case 35: case 36: return cc::above;
  case 30: case 33: return cc::below;
  // Tailandes, lao y tibetano.
  case 3: return cc::below_right;
  case 107: return cc::above_right;
  case 118: return cc::below;
  case 122: return cc::above;
  case 129: return cc::below;
  case 132: return cc::above;
  case 131: return cc::below;
  default: break;
 }
 return klass;
}

inline void recategorize_marks(Buffer& b) {
 for (unsigned i = 0; i < b.len; ++i)
  if (gc_of(b.info[i]) == gc_Mn)
   set_modified_cc(b.info[i], recategorize_combining_class(b.info[i].codepoint, modified_cc(b.info[i])));
}

using Extents = LayoutTables::GlyphExtents;

inline void zero_mark_advances(Buffer& b, unsigned start, unsigned end, bool adjust) {
 for (unsigned i = start; i < end; ++i)
  if (gc_of(b.info[i]) == gc_Mn) {
   if (adjust) {
    b.pos[i].x_offset = sat_sub(b.pos[i].x_offset, b.pos[i].x_advance);
    b.pos[i].y_offset = sat_sub(b.pos[i].y_offset, b.pos[i].y_advance);
   }
   b.pos[i].x_advance = 0;
   b.pos[i].y_advance = 0;
  }
}

inline void position_mark(Context& c, Extents& base, unsigned i, unsigned klass) {
 Buffer& b = c.buffer;
 Extents mark;
 if (!c.tables.glyph_extents(b.info[i].codepoint, mark)) return;
 const std::int32_t y_gap = std::int32_t(c.tables.units_per_em() / 16);
 GlyphPosition& pos = b.pos[i];
 pos.x_offset = pos.y_offset = 0;

 switch (klass) {
  case cc::double_below: case cc::double_above:
   if (!c.rtl) pos.x_offset = clamp32(std::int64_t(base.x_bearing) + base.width - mark.width / 2 - mark.x_bearing);
   else pos.x_offset = clamp32(std::int64_t(base.x_bearing) - mark.width / 2 - mark.x_bearing);
   break;
  default:
   pos.x_offset = clamp32(std::int64_t(base.x_bearing) + (std::int64_t(base.width) - mark.width) / 2 - mark.x_bearing);
   break;
  case cc::attached_below_left: case cc::below_left: case cc::above_left:
   pos.x_offset = sat_sub(base.x_bearing, mark.x_bearing);
   break;
  case cc::attached_above_right: case cc::below_right: case cc::above_right:
   pos.x_offset = clamp32(std::int64_t(base.x_bearing) + base.width - mark.width - mark.x_bearing);
   break;
 }

 switch (klass) {
  case cc::double_below: case cc::below_left: case cc::below: case cc::below_right:
   base.height = sat_sub(base.height, y_gap);
   [[fallthrough]];
  case cc::attached_below_left: case cc::attached_below:
   pos.y_offset = clamp32(std::int64_t(base.y_bearing) + base.height - mark.y_bearing);
   if ((y_gap > 0) == (pos.y_offset > 0)) {
    base.height = sat_sub(base.height, pos.y_offset);
    pos.y_offset = 0;
   }
   base.height = sat_add(base.height, mark.height);
   break;
  case cc::double_above: case cc::above_left: case cc::above: case cc::above_right:
   base.y_bearing = sat_add(base.y_bearing, y_gap);
   base.height = sat_sub(base.height, y_gap);
   [[fallthrough]];
  case cc::attached_above: case cc::attached_above_right:
   pos.y_offset = clamp32(std::int64_t(base.y_bearing) - mark.y_bearing - mark.height);
   if ((y_gap > 0) != (pos.y_offset > 0)) {
    const std::int32_t correction = -(pos.y_offset / 2);
    base.y_bearing = sat_add(base.y_bearing, correction);
    base.height = sat_sub(base.height, correction);
    pos.y_offset = sat_add(pos.y_offset, correction);
   }
   base.y_bearing = sat_sub(base.y_bearing, mark.height);
   base.height = sat_add(base.height, mark.height);
   break;
  default: break;
 }
}

inline void position_around_base(Context& c, unsigned base, unsigned end, bool adjust) {
 Buffer& b = c.buffer;
 Extents base_ext;
 if (!c.tables.glyph_extents(b.info[base].codepoint, base_ext)) {
  zero_mark_advances(b, base + 1, end, adjust);
  return;
 }
 base_ext.y_bearing = sat_add(base_ext.y_bearing, b.pos[base].y_offset);
 base_ext.x_bearing = 0;
 base_ext.width = c.tables.h_advance(b.info[base].codepoint);

 const unsigned base_lig_id = lig_id(b.info[base]);
 const int num_comps = int(lig_num_comps(b.info[base]));
 std::int32_t x_offset = 0, y_offset = 0;
 if (!c.rtl) {
  x_offset = sat_sub(0, b.pos[base].x_advance);
  y_offset = sat_sub(0, b.pos[base].y_advance);
 }
 Extents component = base_ext, cluster = base_ext;
 int last_component = -1;
 unsigned last_class = 255;
 for (unsigned i = base + 1; i < end; ++i) {
  if (modified_cc(b.info[i])) {
   if (num_comps > 1) {
    int this_component = int(lig_comp(b.info[i])) - 1;
    if (!base_lig_id || base_lig_id != lig_id(b.info[i]) || this_component >= num_comps) this_component = num_comps - 1;
    if (last_component != this_component) {
     last_component = this_component;
     last_class = 255;
     component = base_ext;
     if (!c.plan.rtl)
      component.x_bearing = clamp32(std::int64_t(component.x_bearing) + std::int64_t(this_component) * component.width / num_comps);
     else
      component.x_bearing = clamp32(std::int64_t(component.x_bearing) +
                                    std::int64_t(num_comps - 1 - this_component) * component.width / num_comps);
     component.width /= num_comps;
    }
   }
   const unsigned klass = modified_cc(b.info[i]);
   if (last_class != klass) {
    last_class = klass;
    cluster = component;
   }
   position_mark(c, cluster, i, klass);
   b.pos[i].x_advance = 0;
   b.pos[i].y_advance = 0;
   b.pos[i].x_offset = sat_add(b.pos[i].x_offset, x_offset);
   b.pos[i].y_offset = sat_add(b.pos[i].y_offset, y_offset);
  } else if (!c.rtl) {
   x_offset = sat_sub(x_offset, b.pos[i].x_advance);
   y_offset = sat_sub(y_offset, b.pos[i].y_advance);
  } else {
   x_offset = sat_add(x_offset, b.pos[i].x_advance);
   y_offset = sat_add(y_offset, b.pos[i].y_advance);
  }
 }
}

inline void position_cluster(Context& c, unsigned start, unsigned end, bool adjust) {
 if (end - start < 2) return;
 Buffer& b = c.buffer;
 for (unsigned i = start; i < end; ++i) {
  if (is_unicode_mark(b.info[i])) continue;
  unsigned j = i + 1;
  for (; j < end; ++j) {
   if (is_hidden(b.info[j]) || is_default_ignorable(b.info[j])) continue;
   if (!is_unicode_mark(b.info[j])) break;
  }
  position_around_base(c, i, j, adjust);
  i = j - 1;
 }
}

inline void fallback_mark_position(Context& c, bool adjust) {
 Buffer& b = c.buffer;
 unsigned start = 0;
 for (unsigned i = 1; i < b.len; ++i)
  if (!is_unicode_mark(b.info[i]) && !is_hidden(b.info[i]) && !is_default_ignorable(b.info[i])) {
   position_cluster(c, start, i, adjust);
   start = i;
  }
 position_cluster(c, start, b.len, adjust);
}

inline void propagate_attachment_offsets(std::vector<GlyphPosition>& pos, unsigned len, unsigned i, bool forward,
                                         unsigned nesting = max_nesting) {
 const int chain = pos[i].attach_chain;
 const unsigned type = pos[i].attach_type;
 pos[i].attach_chain = 0;
 const unsigned j = unsigned(int(i) + chain);
 if (j >= len) return;
 if (!nesting) return;
 if (pos[j].attach_chain) propagate_attachment_offsets(pos, len, j, forward, nesting - 1);
 if (type & attach_cursive) {
  pos[i].y_offset += pos[j].y_offset;
 } else {
  pos[i].x_offset += pos[j].x_offset;
  if (j < i) {
   if (forward) for (unsigned k = j; k < i; ++k) { pos[i].x_offset -= pos[k].x_advance; pos[i].y_offset -= pos[k].y_advance; }
   else for (unsigned k = j + 1; k < i + 1; ++k) { pos[i].x_offset += pos[k].x_advance; pos[i].y_offset += pos[k].y_advance; }
  } else {
   if (forward) for (unsigned k = i; k < j; ++k) { pos[i].x_offset += pos[k].x_advance; pos[i].y_offset += pos[k].y_advance; }
   else for (unsigned k = i + 1; k < j + 1; ++k) { pos[i].x_offset -= pos[k].x_advance; pos[i].y_offset -= pos[k].y_advance; }
  }
 }
}

} // namespace shape_detail

// Modela `text` con el plan. `clusters` (opcional, mismo tamano) da el grupo de cada caracter;
// por defecto, su indice. El resultado sale en orden visual (invertido si el plan es RTL).
inline bool shape(const LayoutTables& tables, const GlyphSource& font, const ShapePlan& plan,
                  std::span<const char32_t> text, std::span<const std::uint32_t> clusters,
                  std::vector<ShapedGlyph>& result) {
 using namespace shape_detail;
 result.clear();
 Buffer b;
 b.len = unsigned(text.size());
 b.info.resize(b.len);
 for (unsigned i = 0; i < b.len; ++i) {
  b.info[i].codepoint = std::uint32_t(text[i]);
  b.info[i].cluster = clusters.size() == text.size() ? clusters[i] : i;
 }
 b.reset_limits();
 Context c{tables, font, plan, b};
 c.rtl = plan.rtl;

 set_props_all(c);
 form_clusters(b);
 ensure_native_direction(c);
 if (plan.shaper == ShaperKind::thai) preprocess_text_thai(b);
 // substitute_pre
 rotate_chars(c);
 normalize(c);
 setup_masks_fraction(c);
 if (plan.shaper == ShaperKind::arabic) setup_masks_arabic(c);
 if (plan.fallback_mark_positioning) recategorize_marks(b);
 for (unsigned i = 0; i < b.len; ++i) b.info[i].codepoint = b.info[i].glyph_index;
 for (unsigned i = 0; i < b.len; ++i) {
  b.info[i].glyph_props = tables.glyph_props(b.info[i].codepoint);
  b.info[i].lig_props = 0;
  b.info[i].syllable = 0;
 }
 if (plan.fallback_glyph_classes)
  for (unsigned i = 0; i < b.len; ++i)
   b.info[i].glyph_props = std::uint16_t(gc_of(b.info[i]) != gc_Mn || is_default_ignorable(b.info[i]) ? gpi_base : gpi_mark);
 apply_lookups(c, 0);

 // Posicionamiento.
 b.pos.assign(b.len, GlyphPosition{});
 for (unsigned i = 0; i < b.len; ++i) b.pos[i].x_advance = tables.h_advance(b.info[i].codepoint);
 if (c.has_space_fallback) fallback_spaces(c);
 const bool adjust = plan.adjust_mark_positioning_when_zeroing && !c.rtl;
 for (unsigned i = 0; i < b.len; ++i) { b.pos[i].attach_chain = 0; b.pos[i].attach_type = 0; }
 if (plan.apply_gpos) apply_lookups(c, 1);
 if (plan.apply_kern) apply_kern_table(c);
 if (plan.zero_marks)
  for (unsigned i = 0; i < b.len; ++i)
   if (is_mark_glyph(b.info[i])) {
    if (adjust) { b.pos[i].x_offset -= b.pos[i].x_advance; b.pos[i].y_offset -= b.pos[i].y_advance; }
    b.pos[i].x_advance = 0;
    b.pos[i].y_advance = 0;
   }
 if (b.flags.default_ignorables)
  for (unsigned i = 0; i < b.len; ++i)
   if (is_default_ignorable(b.info[i])) { b.pos[i].x_advance = b.pos[i].y_advance = 0; b.pos[i].x_offset = 0; }
 if (b.flags.gpos_attachment) {
  if (!c.rtl) {
   for (unsigned i = 0; i < b.len; ++i) if (b.pos[i].attach_chain) propagate_attachment_offsets(b.pos, b.len, i, true);
  } else {
   for (unsigned i = b.len; i-- > 0;) if (b.pos[i].attach_chain) propagate_attachment_offsets(b.pos, b.len, i, false);
  }
 }
 if (plan.fallback_mark_positioning) fallback_mark_position(c, adjust);
 if (c.rtl) b.reverse();

 // substitute_post: ocultar los ignorables por defecto.
 if (b.flags.default_ignorables) {
  std::uint32_t invisible;
  if (c.nominal(' ', invisible)) {
   for (unsigned i = 0; i < b.len; ++i) if (is_default_ignorable(b.info[i])) b.info[i].codepoint = invisible;
  } else {
   b.delete_glyphs_inplace([](const GlyphInfo& g) { return is_default_ignorable(g); });
  }
 }
 if (plan.shaper == ShaperKind::arabic) apply_stch(c);
 if (!b.successful) return false;
 result.reserve(b.len);
 for (unsigned i = 0; i < b.len; ++i) {
  const GlyphPosition& p = b.pos[i];
  result.push_back({b.info[i].codepoint, b.info[i].cluster, p.x_advance, p.y_advance, p.x_offset, p.y_offset});
 }
 return true;
}

} // namespace aether::rendering::text::shaping
