#pragma once
// Aplicacion de lookups GSUB y GPOS (T7.1): iteradores que saltan glifos segun las banderas
// del lookup, emparejamiento de entrada/contexto, ligaduras, sustituciones contextuales con
// recursion, ajuste por pares, ancla de marcas sobre bases, ligaduras y otras marcas. La
// semantica sigue a la referencia paso a paso; los nombres de las funciones son los mismos
// para poder comparar.
#include <algorithm>
#include <bit>
#include <cstdint>
#include <vector>

#include "ot_buffer.h"
#include "ot_layout.h"

namespace aether::rendering::text::shaping {

inline constexpr unsigned max_nesting = 64;
inline constexpr unsigned max_context_length = 64;

class ApplyContext;

// Como se compara un glifo con el valor que trae la regla.
enum class MatchKind : std::uint8_t { none, glyph, klass, coverage, always };

struct Matcher {
 std::uint32_t lookup_props{};
 std::uint32_t mask{0xFFFFFFFFu};
 bool ignore_zwnj{}, ignore_zwj{}, ignore_hidden{}, per_syllable{};
 std::uint8_t syllable{};
 MatchKind kind{MatchKind::none};
 View data_base; // ClassDef para `klass`, base de los desplazamientos para `coverage`
};

enum class Skip : std::uint8_t { no, yes, maybe };
enum class MayMatch : std::uint8_t { no, yes, maybe };
enum class Match : std::uint8_t { match, not_match, skip };

class SkippyIter {
public:
 unsigned idx{};

 void init(ApplyContext* c, bool context_match);
 void set_lookup_props(std::uint32_t p) noexcept { m_.lookup_props = p; }
 void set_match(MatchKind kind, View base) noexcept { m_.kind = kind; m_.data_base = base; }
 // Valores de la regla: secuencia de u16 desde `data` (vacia = sin datos).
 void set_glyph_data(View data, std::size_t offset) noexcept { data_ = data; data_off_ = offset; has_data_ = bool(data) || offset; }
 void clear_glyph_data() noexcept { data_ = {}; data_off_ = 0; has_data_ = false; }
 void reset(unsigned start);
 void reset_back(unsigned start);
 void reset_fast(unsigned start) noexcept { idx = start; }
 Skip may_skip(const GlyphInfo& info) const;
 Match match(GlyphInfo& info);
 bool next(unsigned* unsafe_to = nullptr);
 bool prev(unsigned* unsafe_from = nullptr);

private:
 MayMatch may_match(const GlyphInfo& info, std::uint32_t value) const;
 std::uint32_t glyph_data() const noexcept { return has_data_ ? data_.u16(data_off_) : 0; }
 void advance() noexcept { if (has_data_) data_off_ += 2; }

 ApplyContext* c_{};
 Matcher m_;
 View data_;
 std::size_t data_off_{};
 bool has_data_{};
 unsigned end_{};
};

class ApplyContext {
public:
 ApplyContext(int table_index, const LayoutTables& tables, Buffer& buffer, bool horizontal, bool forward) noexcept
  : table_index(table_index), tables(tables), table(tables.table(table_index)), buffer(buffer),
    horizontal(horizontal), forward(forward), has_glyph_classes(tables.has_glyph_classes()) {
  iter_input.init(this, false);
  iter_context.init(this, true);
 }

 const int table_index;
 const LayoutTables& tables;
 const View table;
 Buffer& buffer;
 const bool horizontal, forward;
 const bool has_glyph_classes;

 std::uint32_t lookup_mask{1};
 std::uint32_t lookup_props{};
 bool auto_zwnj{true}, auto_zwj{true}, random{}, per_syllable{};
 unsigned nesting_left{max_nesting};
 int last_base{-1};
 unsigned last_base_until{};
 std::vector<unsigned> match_positions = std::vector<unsigned>(8);
 SkippyIter iter_input, iter_context;

 void init_iters() { iter_input.init(this, false); iter_context.init(this, true); }
 void set_lookup_mask(std::uint32_t m) noexcept { lookup_mask = m; last_base = -1; last_base_until = 0; }
 void set_lookup_props(std::uint32_t p) { lookup_props = tables.sanitize_lookup_props(p); init_iters(); }

 bool check_glyph_property(const GlyphInfo& info, std::uint32_t match_props) const noexcept {
  const unsigned gp = info.glyph_props;
  if (gp & match_props & lf_ignore_flags) return false;
  if (gp & gpi_mark) {
   if (match_props & lf_use_mark_filtering_set) return tables.mark_set_covers(match_props >> 16, info.codepoint);
   if (match_props & lf_mark_attachment_type) return (match_props & lf_mark_attachment_type) == (gp & lf_mark_attachment_type);
  }
  return true;
 }

 std::uint32_t random_number() noexcept {
  buffer.random_state = std::uint32_t(std::uint64_t(buffer.random_state) * 48271u % 2147483647u);
  return buffer.random_state;
 }

 // --- Clase de glifo tras una sustitucion ---
 void set_glyph_class(std::uint32_t glyph, unsigned class_guess = 0, bool ligature = false, bool component = false) {
  GlyphInfo& cur = buffer.cur();
  unsigned props = cur.glyph_props | gpi_substituted;
  if (ligature) { props |= gpi_ligated; props &= ~unsigned(gpi_multiplied); }
  if (component) props |= gpi_multiplied;
  if (has_glyph_classes) cur.glyph_props = std::uint16_t((props & gpi_preserve) | tables.glyph_props(glyph));
  else if (class_guess) cur.glyph_props = std::uint16_t((props & gpi_preserve) | class_guess);
  else cur.glyph_props = std::uint16_t(props);
 }
 void replace_glyph(std::uint32_t g) { set_glyph_class(g); buffer.replace_glyph(g); }
 void replace_glyph_inplace(std::uint32_t g) { set_glyph_class(g); buffer.cur().codepoint = g; }
 void replace_glyph_with_ligature(std::uint32_t g, unsigned klass) { set_glyph_class(g, klass, true); buffer.replace_glyph(g); }
 void output_glyph_for_component(std::uint32_t g, unsigned klass) { set_glyph_class(g, klass, false, true); buffer.output_glyph(g); }

 // Aplica el lookup `index` al glifo actual (para las reglas contextuales).
 bool recurse(unsigned index);
 // Aplica las subtablas del lookup al glifo actual; gana la primera que aplica.
 bool apply_lookup_at_cursor(const LookupView& l);

 bool apply_subtable(View st, unsigned type);

private:
 bool apply_gsub(View st, unsigned type);
 bool apply_gpos(View st, unsigned type);
};

// ---------------------------------------------------------------------------------------------
// Iterador

inline void SkippyIter::init(ApplyContext* c, bool context_match) {
 c_ = c;
 end_ = c->buffer.len;
 clear_glyph_data();
 m_ = Matcher{};
 m_.lookup_props = c->lookup_props;
 m_.ignore_zwnj = c->table_index == 1 || (context_match && c->auto_zwnj);
 m_.ignore_zwj = context_match || c->auto_zwj;
 m_.ignore_hidden = c->table_index == 1;
 m_.mask = context_match ? 0xFFFFFFFFu : c->lookup_mask;
 m_.per_syllable = c->table_index == 0 && c->per_syllable;
 m_.syllable = 0;
}

inline void SkippyIter::reset(unsigned start) {
 idx = start;
 end_ = c_->buffer.len;
 m_.syllable = c_->buffer.idx < c_->buffer.len ? c_->buffer.cur().syllable : 0;
}
inline void SkippyIter::reset_back(unsigned start) {
 idx = start;
 m_.syllable = c_->buffer.idx < c_->buffer.len ? c_->buffer.cur().syllable : 0;
}

inline Skip SkippyIter::may_skip(const GlyphInfo& info) const {
 if (!c_->check_glyph_property(info, m_.lookup_props)) return Skip::yes;
 if (is_default_ignorable(info) && (m_.ignore_zwnj || !is_zwnj(info)) && (m_.ignore_zwj || !is_zwj(info)) &&
     (m_.ignore_hidden || !is_hidden(info)))
  return Skip::maybe;
 return Skip::no;
}

inline MayMatch SkippyIter::may_match(const GlyphInfo& info, std::uint32_t value) const {
 if (!(info.mask & m_.mask) || (m_.per_syllable && m_.syllable && m_.syllable != info.syllable)) return MayMatch::no;
 switch (m_.kind) {
  case MatchKind::none: return MayMatch::maybe;
  case MatchKind::glyph: return info.codepoint == value ? MayMatch::yes : MayMatch::no;
  case MatchKind::klass: return class_of(m_.data_base, info.codepoint) == value ? MayMatch::yes : MayMatch::no;
  case MatchKind::coverage: return coverage_index(m_.data_base.at(value), info.codepoint) != not_covered ? MayMatch::yes : MayMatch::no;
  case MatchKind::always: return MayMatch::yes;
 }
 return MayMatch::maybe;
}

inline Match SkippyIter::match(GlyphInfo& info) {
 const Skip skip = may_skip(info);
 if (skip == Skip::yes) return Match::skip;
 const MayMatch mm = may_match(info, glyph_data());
 if (mm == MayMatch::yes || (mm == MayMatch::maybe && skip == Skip::no)) return Match::match;
 if (skip == Skip::no) return Match::not_match;
 return Match::skip;
}

inline bool SkippyIter::next(unsigned* unsafe_to) {
 auto& info = c_->buffer.info;
 const int stop = int(end_) - 1;
 while (int(idx) < stop) {
  idx++;
  switch (match(info[idx])) {
   case Match::match: advance(); return true;
   case Match::not_match: if (unsafe_to) *unsafe_to = idx + 1; return false;
   case Match::skip: continue;
  }
 }
 if (unsafe_to) *unsafe_to = end_;
 return false;
}

inline bool SkippyIter::prev(unsigned* unsafe_from) {
 auto& out = c_->buffer.have_output ? c_->buffer.out : c_->buffer.info;
 while (idx > 0) {
  idx--;
  switch (match(out[idx])) {
   case Match::match: advance(); return true;
   case Match::not_match: if (unsafe_from) *unsafe_from = std::max(1u, idx) - 1u; return false;
   case Match::skip: continue;
  }
 }
 if (unsafe_from) *unsafe_from = 0;
 return false;
}

// ---------------------------------------------------------------------------------------------
// Emparejamiento de entrada, retroceso y anticipacion

// Valores de una regla: `data` apunta al primer u16 (el del segundo glifo para la entrada).
struct RuleData { View data; std::size_t offset; };

inline bool match_input(ApplyContext& c, unsigned count, RuleData input, MatchKind kind, View base,
                        unsigned* end_position, unsigned* total_component_count = nullptr) {
 Buffer& buffer = c.buffer;
 if (count == 1) {
  *end_position = buffer.idx + 1;
  c.match_positions[0] = buffer.idx;
  if (total_component_count) *total_component_count = lig_num_comps(buffer.cur());
  return true;
 }
 if (count > max_context_length) return false;
 auto& it = c.iter_input;
 it.reset(buffer.idx);
 it.set_match(kind, base);
 it.set_glyph_data(input.data, input.offset);
 unsigned total = 0;
 const unsigned first_lig_id = lig_id(buffer.cur());
 const unsigned first_lig_comp = lig_comp(buffer.cur());
 enum { not_checked, may_not_skip, may_skip } ligbase = not_checked;
 for (unsigned i = 1; i < count; ++i) {
  unsigned unsafe_to;
  if (!it.next(&unsafe_to)) { *end_position = unsafe_to; return false; }
  if (i + 1 > c.match_positions.size()) c.match_positions.resize(i + 1);
  c.match_positions[i] = it.idx;
  const GlyphInfo& g = buffer.info[it.idx];
  const unsigned this_lig_id = lig_id(g), this_lig_comp = lig_comp(g);
  if (first_lig_id && first_lig_comp) {
   if (first_lig_id != this_lig_id || first_lig_comp != this_lig_comp) {
    if (ligbase == not_checked) {
     bool found = false;
     unsigned j = buffer.out_len;
     auto& out = buffer.have_output ? buffer.out : buffer.info;
     while (j && lig_id(out[j - 1]) == first_lig_id) {
      if (lig_comp(out[j - 1]) == 0) { j--; found = true; break; }
      j--;
     }
     ligbase = found && it.may_skip(out[j]) == Skip::yes ? may_skip : may_not_skip;
    }
    if (ligbase == may_not_skip) return false;
   }
  } else if (this_lig_id && this_lig_comp && this_lig_id != first_lig_id) {
   return false;
  }
  total += lig_num_comps_in_ligation(g);
 }
 *end_position = it.idx + 1;
 if (total_component_count) *total_component_count = total + lig_num_comps(buffer.cur());
 c.match_positions[0] = buffer.idx;
 return true;
}

inline void ligate_input(ApplyContext& c, unsigned count, unsigned match_end, std::uint32_t lig_glyph,
                         unsigned total_component_count) {
 Buffer& buffer = c.buffer;
 buffer.merge_clusters(buffer.idx, match_end);
 bool is_base_ligature = is_base_glyph(buffer.info[c.match_positions[0]]);
 bool is_mark_ligature = is_mark_glyph(buffer.info[c.match_positions[0]]);
 for (unsigned i = 1; i < count; ++i)
  if (!is_mark_glyph(buffer.info[c.match_positions[i]])) { is_base_ligature = false; is_mark_ligature = false; break; }
 const bool is_ligature = !is_base_ligature && !is_mark_ligature;
 const unsigned klass = is_ligature ? gpi_ligature : 0;
 unsigned id = 0;
 if (is_ligature) {
  do id = buffer.next_serial() & 7; while (!id);
 }
 unsigned last_lig_id = lig_id(buffer.cur());
 unsigned last_num_components = lig_num_comps(buffer.cur());
 unsigned components_so_far = last_num_components;
 if (is_ligature) {
  set_lig_props_for_ligature(buffer.cur(), id, total_component_count);
  if (gc_of(buffer.cur()) == gc_Mn) set_general_category(buffer.cur(), gc_Lo);
 }
 c.replace_glyph_with_ligature(lig_glyph, klass);
 for (unsigned i = 1; i < count; ++i) {
  while (buffer.idx < c.match_positions[i] && buffer.successful) {
   if (is_ligature) {
    unsigned this_comp = lig_comp(buffer.cur());
    if (this_comp == 0) this_comp = last_num_components;
    const unsigned new_lig_comp = components_so_far - last_num_components + std::min(this_comp, last_num_components);
    set_lig_props_for_mark(buffer.cur(), id, new_lig_comp);
   }
   buffer.next_glyph();
  }
  last_lig_id = lig_id(buffer.cur());
  last_num_components = lig_num_comps_in_ligation(buffer.cur());
  components_so_far += last_num_components;
  buffer.idx++;
 }
 if (!is_mark_ligature && last_lig_id) {
  for (unsigned i = buffer.idx; i < buffer.len; ++i) {
   if (last_lig_id != lig_id(buffer.info[i])) break;
   const unsigned this_comp = lig_comp(buffer.info[i]);
   if (!this_comp) break;
   const unsigned new_lig_comp = components_so_far - last_num_components + std::min(this_comp, last_num_components);
   set_lig_props_for_mark(buffer.info[i], id, new_lig_comp);
  }
 }
}

inline bool match_backtrack(ApplyContext& c, unsigned count, RuleData data, MatchKind kind, View base, unsigned* match_start) {
 if (!count) { *match_start = c.buffer.backtrack_len(); return true; }
 auto& it = c.iter_context;
 it.reset_back(c.buffer.backtrack_len());
 it.set_match(kind, base);
 it.set_glyph_data(data.data, data.offset);
 for (unsigned i = 0; i < count; ++i) {
  unsigned unsafe_from;
  if (!it.prev(&unsafe_from)) { *match_start = unsafe_from; return false; }
 }
 *match_start = it.idx;
 return true;
}

inline bool match_lookahead(ApplyContext& c, unsigned count, RuleData data, MatchKind kind, View base,
                            unsigned start_index, unsigned* end_index) {
 if (!count) { *end_index = start_index; return true; }
 auto& it = c.iter_context;
 it.reset(start_index - 1);
 it.set_match(kind, base);
 it.set_glyph_data(data.data, data.offset);
 for (unsigned i = 0; i < count; ++i) {
  unsigned unsafe_to;
  if (!it.next(&unsafe_to)) { *end_index = unsafe_to; return false; }
 }
 *end_index = it.idx + 1;
 return true;
}

// Registros {indice de secuencia, indice de lookup} de 4 bytes desde `records`.
inline void apply_lookup(ApplyContext& c, unsigned count, View records, std::size_t records_off,
                         unsigned lookup_count, unsigned match_end) {
 Buffer& buffer = c.buffer;
 int end;
 {
  const unsigned bl = buffer.backtrack_len();
  end = int(bl + match_end - buffer.idx);
  const int delta = int(bl) - int(buffer.idx);
  for (unsigned j = 0; j < count; ++j) c.match_positions[j] = unsigned(int(c.match_positions[j]) + delta);
 }
 for (unsigned i = 0; i < lookup_count && buffer.successful; ++i) {
  const unsigned idx = records.u16(records_off + std::size_t(i) * 4);
  const unsigned lookup_index = records.u16(records_off + std::size_t(i) * 4 + 2);
  if (idx >= count) continue;
  const unsigned orig_len = buffer.backtrack_len() + buffer.lookahead_len();
  if (c.match_positions[idx] >= orig_len) continue;
  if (!buffer.move_to(c.match_positions[idx])) break;
  if (buffer.max_ops <= 0) break;
  if (!c.recurse(lookup_index)) continue;
  const unsigned new_len = buffer.backtrack_len() + buffer.lookahead_len();
  int delta = int(new_len) - int(orig_len);
  if (!delta) continue;
  end += delta;
  if (end < int(c.match_positions[idx])) {
   delta += int(c.match_positions[idx]) - end;
   end = int(c.match_positions[idx]);
  }
  unsigned next = idx + 1;
  if (delta > 0) {
   if (unsigned(delta) + count > max_context_length) break;
   if (count + unsigned(delta) > c.match_positions.size()) c.match_positions.resize(count + unsigned(delta));
  } else {
   delta = std::max(delta, int(next) - int(count));
   next = unsigned(int(next) - delta);
  }
  // memmove(match_positions + next + delta, match_positions + next, count - next)
  {
   const int from = int(next), to = int(next) + delta, n = int(count) - int(next);
   if (n > 0) {
    if (to > from) std::copy_backward(c.match_positions.begin() + from, c.match_positions.begin() + from + n, c.match_positions.begin() + to + n);
    else std::copy(c.match_positions.begin() + from, c.match_positions.begin() + from + n, c.match_positions.begin() + to);
   }
  }
  next = unsigned(int(next) + delta);
  count = unsigned(int(count) + delta);
  for (unsigned j = idx + 1; j < next; ++j) c.match_positions[j] = c.match_positions[j - 1] + 1;
  for (; next < count; ++next) c.match_positions[next] = unsigned(int(c.match_positions[next]) + delta);
 }
 buffer.move_to(unsigned(std::max(end, 0)));
}

inline bool context_apply_lookup(ApplyContext& c, unsigned input_count, RuleData input, MatchKind kind, View base,
                                 unsigned lookup_count, View records, std::size_t records_off) {
 if (input_count > max_context_length) return false;
 unsigned match_end = 0;
 if (match_input(c, input_count, input, kind, base, &match_end)) {
  apply_lookup(c, input_count, records, records_off, lookup_count, match_end);
  return true;
 }
 return false;
}

struct ChainMatch { MatchKind kind; View base; };

inline bool chain_context_apply_lookup(ApplyContext& c, unsigned backtrack_count, RuleData backtrack,
                                       unsigned input_count, RuleData input, unsigned lookahead_count,
                                       RuleData lookahead, unsigned lookup_count, View records,
                                       std::size_t records_off, const ChainMatch (&m)[3]) {
 if (input_count > max_context_length) return false;
 unsigned start_index = c.buffer.out_len;
 unsigned end_index = c.buffer.idx;
 unsigned match_end = 0;
 if (!(match_input(c, input_count, input, m[1].kind, m[1].base, &match_end) && ((end_index = match_end), true) &&
       match_lookahead(c, lookahead_count, lookahead, m[2].kind, m[2].base, match_end, &end_index)))
  return false;
 if (!match_backtrack(c, backtrack_count, backtrack, m[0].kind, m[0].base, &start_index)) return false;
 apply_lookup(c, input_count, records, records_off, lookup_count, match_end);
 return true;
}

// ---------------------------------------------------------------------------------------------
// Subtablas contextuales (comunes a GSUB tipos 5/6 y GPOS tipos 7/8)

inline bool apply_context(ApplyContext& c, View st) {
 const std::uint32_t g = c.buffer.cur().codepoint;
 const unsigned format = st.u16(0);
 auto apply_rule_set = [&](View set, MatchKind kind, View base) {
  const std::size_t n = set.fit(2, set.u16(0), 2);
  for (std::size_t r = 0; r < n; ++r) {
   const View rule = set.off16(2 + r * 2);
   const unsigned input_count = rule.u16(0), lookup_count = rule.u16(2);
   const std::size_t records = 4 + std::size_t(input_count ? input_count - 1 : 0) * 2;
   if (context_apply_lookup(c, input_count, RuleData{rule, 4}, kind, base, lookup_count, rule, records)) return true;
  }
  return false;
 };
 if (format == 1) {
  const unsigned index = coverage_index(st.off16(2), g);
  if (index == not_covered) return false;
  const View set = index < st.fit(6, st.u16(4), 2) ? st.off16(6 + std::size_t(index) * 2) : View{};
  return apply_rule_set(set, MatchKind::glyph, {});
 }
 if (format == 2) {
  if (coverage_index(st.off16(2), g) == not_covered) return false;
  const View class_def = st.off16(4);
  const unsigned klass = class_of(class_def, g);
  const View set = klass < st.fit(8, st.u16(6), 2) ? st.off16(8 + std::size_t(klass) * 2) : View{};
  return apply_rule_set(set, MatchKind::klass, class_def);
 }
 if (format == 3) {
  const unsigned glyph_count = st.u16(2), lookup_count = st.u16(4);
  if (coverage_index(st.off16(6), g) == not_covered) return false;
  return context_apply_lookup(c, glyph_count, RuleData{st, 8}, MatchKind::coverage, st, lookup_count, st,
                              6 + std::size_t(glyph_count) * 2);
 }
 return false;
}

inline bool apply_chain_context(ApplyContext& c, View st) {
 const std::uint32_t g = c.buffer.cur().codepoint;
 const unsigned format = st.u16(0);
 auto apply_rule_set = [&](View set, const ChainMatch (&m)[3]) {
  const std::size_t n = set.fit(2, set.u16(0), 2);
  for (std::size_t r = 0; r < n; ++r) {
   const View rule = set.off16(2 + r * 2);
   std::size_t o = 0;
   const unsigned bc = rule.u16(o); const std::size_t b_off = o + 2; o = b_off + std::size_t(bc) * 2;
   const unsigned ic = rule.u16(o); const std::size_t i_off = o + 2; o = i_off + std::size_t(ic ? ic - 1 : 0) * 2;
   const unsigned lc = rule.u16(o); const std::size_t l_off = o + 2; o = l_off + std::size_t(lc) * 2;
   const unsigned kc = rule.u16(o); const std::size_t r_off = o + 2;
   if (chain_context_apply_lookup(c, bc, RuleData{rule, b_off}, ic, RuleData{rule, i_off}, lc, RuleData{rule, l_off}, kc,
                                  rule, r_off, m))
    return true;
  }
  return false;
 };
 if (format == 1) {
  const unsigned index = coverage_index(st.off16(2), g);
  if (index == not_covered) return false;
  const View set = index < st.fit(6, st.u16(4), 2) ? st.off16(6 + std::size_t(index) * 2) : View{};
  const ChainMatch m[3] = {{MatchKind::glyph, {}}, {MatchKind::glyph, {}}, {MatchKind::glyph, {}}};
  return apply_rule_set(set, m);
 }
 if (format == 2) {
  if (coverage_index(st.off16(2), g) == not_covered) return false;
  const View back = st.off16(4), input = st.off16(6), ahead = st.off16(8);
  const unsigned klass = class_of(input, g);
  const View set = klass < st.fit(12, st.u16(10), 2) ? st.off16(12 + std::size_t(klass) * 2) : View{};
  const ChainMatch m[3] = {{MatchKind::klass, back}, {MatchKind::klass, input}, {MatchKind::klass, ahead}};
  return apply_rule_set(set, m);
 }
 if (format == 3) {
  std::size_t o = 2;
  const unsigned bc = st.u16(o); const std::size_t b_off = o + 2; o = b_off + std::size_t(bc) * 2;
  const unsigned ic = st.u16(o); const std::size_t i_off = o + 2; o = i_off + std::size_t(ic) * 2;
  const unsigned lc = st.u16(o); const std::size_t l_off = o + 2; o = l_off + std::size_t(lc) * 2;
  const unsigned kc = st.u16(o); const std::size_t r_off = o + 2;
  if (coverage_index(st.at(ic ? st.u16(i_off) : 0), g) == not_covered) return false;
  const ChainMatch m[3] = {{MatchKind::coverage, st}, {MatchKind::coverage, st}, {MatchKind::coverage, st}};
  return chain_context_apply_lookup(c, bc, RuleData{st, b_off}, ic, RuleData{st, i_off + 2}, lc, RuleData{st, l_off}, kc,
                                    st, r_off, m);
 }
 return false;
}

// ---------------------------------------------------------------------------------------------
// GSUB

inline bool ApplyContext::apply_gsub(View st, unsigned type) {
 Buffer& b = buffer;
 const std::uint32_t g = b.cur().codepoint;
 switch (type) {
  case 1: { // Sustitucion simple
   const unsigned format = st.u16(0);
   const unsigned index = coverage_index(st.off16(2), g);
   if (index == not_covered) return false;
   if (format == 1) { replace_glyph((g + std::uint32_t(st.s16(4))) & 0xFFFFu); return true; }
   if (format == 2) {
    if (index >= st.fit(6, st.u16(4), 2)) return false;
    replace_glyph(st.u16(6 + std::size_t(index) * 2));
    return true;
   }
   return false;
  }
  case 2: { // Multiple
   if (st.u16(0) != 1) return false;
   const unsigned index = coverage_index(st.off16(2), g);
   if (index == not_covered) return false;
   const View seq = index < st.fit(6, st.u16(4), 2) ? st.off16(6 + std::size_t(index) * 2) : View{};
   const std::size_t count = seq.fit(2, seq.u16(0), 2);
   if (count == 1) { replace_glyph(seq.u16(2)); return true; }
   if (count == 0) { b.delete_glyph(); return true; }
   const unsigned klass = is_ligature_glyph(b.cur()) ? gpi_base : 0;
   const unsigned id = lig_id(b.cur());
   for (std::size_t i = 0; i < count; ++i) {
    if (!id) set_lig_props_for_mark(b.cur(), 0, unsigned(i));
    output_glyph_for_component(seq.u16(2 + i * 2), klass);
   }
   b.skip_glyph();
   return true;
  }
  case 3: { // Alternativa
   if (st.u16(0) != 1) return false;
   const unsigned index = coverage_index(st.off16(2), g);
   if (index == not_covered) return false;
   const View set = index < st.fit(6, st.u16(4), 2) ? st.off16(6 + std::size_t(index) * 2) : View{};
   const std::size_t count = set.fit(2, set.u16(0), 2);
   if (!count) return false;
   const unsigned shift = unsigned(std::countr_zero(lookup_mask));
   unsigned alt = (lookup_mask & b.cur().mask) >> shift;
   if (alt == 255 && random) alt = random_number() % unsigned(count) + 1;
   if (alt > count || alt == 0) return false;
   replace_glyph(set.u16(2 + std::size_t(alt - 1) * 2));
   return true;
  }
  case 4: { // Ligadura
   if (st.u16(0) != 1) return false;
   const unsigned index = coverage_index(st.off16(2), g);
   if (index == not_covered) return false;
   const View set = index < st.fit(6, st.u16(4), 2) ? st.off16(6 + std::size_t(index) * 2) : View{};
   const std::size_t n = set.fit(2, set.u16(0), 2);
   for (std::size_t i = 0; i < n; ++i) {
    const View lig = set.off16(2 + i * 2);
    const unsigned count = lig.u16(2);
    const std::uint32_t lig_glyph = lig.u16(0);
    if (!count) continue;
    if (count == 1) { replace_glyph(lig_glyph); return true; }
    if (count > max_context_length) return false;
    unsigned total = 0, match_end = 0;
    if (!match_input(*this, count, RuleData{lig, 4}, MatchKind::glyph, {}, &match_end, &total)) continue;
    ligate_input(*this, count, match_end, lig_glyph, total);
    return true;
   }
   return false;
  }
  case 5: return apply_context(*this, st);
  case 6: return apply_chain_context(*this, st);
  case 8: { // Encadenada inversa
   if (st.u16(0) != 1) return false;
   const unsigned index = coverage_index(st.off16(2), g);
   if (index == not_covered) return false;
   if (nesting_left != max_nesting) return false;
   std::size_t o = 4;
   const unsigned bc = st.u16(o); const std::size_t b_off = o + 2; o = b_off + std::size_t(bc) * 2;
   const unsigned lc = st.u16(o); const std::size_t l_off = o + 2; o = l_off + std::size_t(lc) * 2;
   const unsigned sc = st.u16(o); const std::size_t s_off = o + 2;
   if (index >= sc) return false;
   unsigned start_index = 0, end_index = 0;
   if (match_backtrack(*this, bc, RuleData{st, b_off}, MatchKind::coverage, st, &start_index) &&
       match_lookahead(*this, lc, RuleData{st, l_off}, MatchKind::coverage, st, b.idx + 1, &end_index)) {
    replace_glyph_inplace(st.u16(s_off + std::size_t(index) * 2));
    return true;
   }
   return false;
  }
  default: return false;
 }
}

// ---------------------------------------------------------------------------------------------
// GPOS

inline unsigned value_len(unsigned format) noexcept { return unsigned(std::popcount(format)); }

// Aplica un ValueRecord (los dispositivos no cuentan: tamano por em, sin ppem).
inline bool apply_value(const ApplyContext& c, unsigned format, View v, std::size_t o, GlyphPosition& p) noexcept {
 bool ret = false;
 if (!format) return ret;
 auto get = [&]() { const std::int16_t x = v.s16(o); ret |= x != 0; o += 2; return std::int32_t(x); };
 if (format & 0x0001) p.x_offset += get();
 if (format & 0x0002) p.y_offset += get();
 if (format & 0x0004) { if (c.horizontal) p.x_advance += get(); else o += 2; }
 if (format & 0x0008) { if (!c.horizontal) p.y_advance -= get(); else o += 2; }
 return ret;
}

struct Anchor { std::int32_t x{}, y{}; };
inline Anchor read_anchor(View a) noexcept {
 const unsigned f = a.u16(0);
 if (f == 1 || f == 2 || f == 3) return {a.s16(2), a.s16(4)};
 return {};
}

// Ancla valida para el enlace cursivo: formato 1, 2 o 3 completo; otro formato
// se acepta y vale (0, 0), como en la referencia.
inline bool anchor_ok(View a) noexcept {
 if (a.n < 2) return false;
 switch (a.u16(0)) {
  case 1: return a.n >= 6;
  case 2: return a.n >= 8;
  case 3: return a.n >= 10;
  default: return true;
 }
}

inline std::int32_t sat32(std::int64_t v) noexcept {
 return std::int32_t(std::clamp<std::int64_t>(v, INT32_MIN, INT32_MAX));
}

// Invierte la cadena cursiva previa de `i` para que todo su arbol cuelgue del
// nuevo padre.
inline void reverse_cursive_minor_offset(std::vector<GlyphPosition>& pos, unsigned len, unsigned i, bool horizontal,
                                         unsigned new_parent, unsigned nesting = 0) {
 if (nesting > max_nesting) return;
 const int chain = pos[i].attach_chain;
 const unsigned type = pos[i].attach_type;
 if (!chain || !(type & attach_cursive)) return;
 pos[i].attach_chain = 0;
 const unsigned j = unsigned(int(i) + chain);
 if (j >= len) return;
 if (j == new_parent) return;
 const int reversed = -chain;
 if (reversed < INT16_MIN || reversed > INT16_MAX) return;
 reverse_cursive_minor_offset(pos, len, j, horizontal, new_parent, nesting + 1);
 if (horizontal) pos[j].y_offset = sat32(-std::int64_t(pos[i].y_offset));
 else pos[j].x_offset = sat32(-std::int64_t(pos[i].x_offset));
 pos[j].attach_chain = std::int16_t(reversed);
 pos[j].attach_type = std::uint8_t(type);
}

// Matriz de anclas (BaseArray, LigatureAttach, Mark2Array): filas u16 y desplazamientos.
inline View matrix_anchor(View m, unsigned row, unsigned col, unsigned cols, bool& found) noexcept {
 found = false;
 const unsigned rows = m.u16(0);
 if (row >= rows || col >= cols) return {};
 const std::size_t o = 2 + (std::size_t(row) * cols + col) * 2;
 if (o + 2 > m.n) return {};
 const unsigned off = m.u16(o);
 found = off != 0;
 return m.at(off);
}

inline std::int32_t resolve_cross_offset(const Buffer& b, unsigned glyph_pos, bool horizontal) noexcept {
 const auto& pos = b.pos;
 std::int32_t offset = horizontal ? pos[glyph_pos].y_offset : pos[glyph_pos].x_offset;
 while (pos[glyph_pos].attach_type & attach_cursive) {
  const int chain = pos[glyph_pos].attach_chain;
  if (!chain) break;
  const unsigned parent = unsigned(int(glyph_pos) + chain);
  if (parent >= b.len) break;
  glyph_pos = parent;
  offset += horizontal ? pos[glyph_pos].y_offset : pos[glyph_pos].x_offset;
 }
 return offset;
}

inline bool mark_array_apply(ApplyContext& c, View mark_array, unsigned mark_index, unsigned glyph_index,
                             View anchors, unsigned class_count, unsigned glyph_pos) {
 Buffer& b = c.buffer;
 const bool in_range = mark_index < mark_array.fit(2, mark_array.u16(0), 4);
 const std::size_t r = 2 + std::size_t(mark_index) * 4;
 const unsigned mark_class = in_range ? mark_array.u16(r) : 0;
 const View mark_anchor = in_range ? mark_array.at(mark_array.u16(r + 2)) : View{};
 bool found;
 const View glyph_anchor = matrix_anchor(anchors, glyph_index, mark_class, class_count, found);
 if (!found) return false;
 const Anchor ma = read_anchor(mark_anchor), ga = read_anchor(glyph_anchor);
 const std::int32_t base_offset = resolve_cross_offset(b, glyph_pos, c.horizontal);
 GlyphPosition& mark = b.cur_pos();
 const int chain = int(glyph_pos) - int(b.idx);
 if (chain < INT16_MIN || chain > INT16_MAX) {
  mark.attach_chain = 0;
 } else {
  mark.attach_chain = std::int16_t(chain);
  mark.attach_type = attach_mark;
  mark.x_offset = ga.x - ma.x;
  mark.y_offset = ga.y - ma.y;
  if (c.horizontal) mark.y_offset += base_offset; else mark.x_offset += base_offset;
  b.flags.gpos_attachment = true;
 }
 b.idx++;
 return true;
}

// Busca hacia atras la base de una marca (con cache entre marcas del mismo lookup).
template <class Accept>
inline bool find_mark_base(ApplyContext& c, Accept accept, View cov) {
 Buffer& b = c.buffer;
 auto& it = c.iter_input;
 it.set_lookup_props(lf_ignore_marks);
 if (c.last_base_until > b.idx) { c.last_base_until = 0; c.last_base = -1; }
 for (unsigned j = b.idx; j > c.last_base_until; --j) {
  Match m = it.match(b.info[j - 1]);
  if (m == Match::match && !accept(j - 1) && coverage_index(cov, b.info[j - 1].codepoint) == not_covered) m = Match::skip;
  if (m == Match::match) { c.last_base = int(j) - 1; break; }
 }
 c.last_base_until = b.idx;
 return c.last_base != -1;
}

inline bool ApplyContext::apply_gpos(View st, unsigned type) {
 Buffer& b = buffer;
 const std::uint32_t g = b.cur().codepoint;
 switch (type) {
  case 1: { // Ajuste simple
   const unsigned format = st.u16(0);
   const unsigned index = coverage_index(st.off16(2), g);
   if (index == not_covered) return false;
   const unsigned vf = st.u16(4);
   if (format == 1) { apply_value(*this, vf, st, 6, b.cur_pos()); b.idx++; return true; }
   if (format == 2) {
    if (index >= st.u16(6)) return false;
    apply_value(*this, vf, st, 8 + std::size_t(index) * value_len(vf) * 2, b.cur_pos());
    b.idx++;
    return true;
   }
   return false;
  }
  case 2: { // Ajuste por pares
   const unsigned format = st.u16(0);
   const unsigned index = coverage_index(st.off16(2), g);
   if (index == not_covered) return false;
   const unsigned vf1 = st.u16(4), vf2 = st.u16(6);
   const unsigned len1 = value_len(vf1), len2 = value_len(vf2);
   auto& it = iter_input;
   it.reset_fast(b.idx);
   unsigned unsafe_to;
   if (!it.next(&unsafe_to)) return false;
   if (format == 1) {
    const View set = index < st.fit(10, st.u16(8), 2) ? st.off16(10 + std::size_t(index) * 2) : View{};
    const std::size_t record = (1 + len1 + len2) * 2;
    std::size_t lo = 0, hi = set.fit(2, set.u16(0), record);
    const std::uint32_t second = b.info[it.idx].codepoint;
    unsigned pos = it.idx;
    while (lo < hi) {
     const std::size_t mid = (lo + hi) / 2;
     const std::size_t r = 2 + mid * record;
     const unsigned v = set.u16(r);
     if (second < v) hi = mid;
     else if (second > v) lo = mid + 1;
     else {
      if (len1) apply_value(*this, vf1, set, r + 2, b.cur_pos());
      if (len2) apply_value(*this, vf2, set, r + 2 + std::size_t(len1) * 2, b.pos[pos]);
      if (len2) pos++;
      b.idx = pos;
      return true;
     }
    }
    return false;
   }
   if (format == 2) {
    const unsigned k1 = class_of(st.off16(8), g), k2 = class_of(st.off16(10), b.info[it.idx].codepoint);
    const unsigned c1 = st.u16(12), c2 = st.u16(14);
    if (k1 >= c1 || k2 >= c2) return false;
    const std::size_t v = 16 + (std::size_t(k1) * c2 + k2) * (len1 + len2) * 2;
    if (len1) apply_value(*this, vf1, st, v, b.cur_pos());
    if (len2) apply_value(*this, vf2, st, v + std::size_t(len1) * 2, b.pos[it.idx]);
    if (len2) it.idx++;
    b.idx = it.idx;
    return true;
   }
   return false;
  }
  case 3: { // Enlace cursivo (salida del anterior con entrada del actual)
   if (st.u16(0) != 1) return false;
   const View cov = st.off16(2);
   const unsigned records = st.fit(6, st.u16(4), 4);
   const auto anchor = [&](unsigned index, unsigned which) -> View {
    if (index >= records) return {};
    const unsigned off = st.u16(6 + std::size_t(index) * 4 + which * 2);
    return off ? st.at(off) : View{};
   };
   const View entry = anchor(coverage_index(cov, g), 0);
   if (!anchor_ok(entry)) return false;
   auto& it = iter_input;
   it.reset_fast(b.idx);
   if (!it.prev()) return false;
   const unsigned i = it.idx, j = b.idx;
   const View exit = anchor(coverage_index(cov, b.info[i].codepoint), 1);
   if (!anchor_ok(exit)) return false;
   const Anchor ex = read_anchor(exit), en = read_anchor(entry);
   auto& pos = b.pos;
   if (horizontal) {
    if (forward) { // izquierda a derecha
     pos[i].x_advance = sat32(std::int64_t(ex.x) + pos[i].x_offset);
     const std::int32_t d = sat32(std::int64_t(en.x) + pos[j].x_offset);
     pos[j].x_advance = sat32(std::int64_t(pos[j].x_advance) - d);
     pos[j].x_offset = sat32(std::int64_t(pos[j].x_offset) - d);
    } else {
     const std::int32_t d = sat32(std::int64_t(ex.x) + pos[i].x_offset);
     pos[i].x_advance = sat32(std::int64_t(pos[i].x_advance) - d);
     pos[i].x_offset = sat32(std::int64_t(pos[i].x_offset) - d);
     pos[j].x_advance = sat32(std::int64_t(en.x) + pos[j].x_offset);
    }
   }
   unsigned child = i, parent = j;
   std::int32_t x_offset = sat32(std::int64_t(en.x) - ex.x), y_offset = sat32(std::int64_t(en.y) - ex.y);
   if (!(lookup_props & lf_right_to_left)) {
    std::swap(child, parent);
    x_offset = sat32(-std::int64_t(x_offset));
    y_offset = sat32(-std::int64_t(y_offset));
   }
   reverse_cursive_minor_offset(pos, b.len, child, horizontal, parent);
   const int chain = int(parent) - int(child);
   if (chain < INT16_MIN || chain > INT16_MAX) {
    pos[child].attach_chain = 0;
    b.idx++;
    return true;
   }
   pos[child].attach_chain = std::int16_t(chain);
   pos[child].attach_type = attach_cursive;
   b.flags.gpos_attachment = true;
   if (horizontal) pos[child].y_offset = y_offset; else pos[child].x_offset = x_offset;
   if (pos[parent].attach_chain == -pos[child].attach_chain) {
    pos[parent].attach_chain = 0;
    if (horizontal) pos[parent].y_offset = 0; else pos[parent].x_offset = 0;
   }
   b.idx++;
   return true;
  }
  case 4: { // Marca sobre base
   if (st.u16(0) != 1) return false;
   const unsigned mark_index = coverage_index(st.off16(2), g);
   if (mark_index == not_covered) return false;
   const View base_cov = st.off16(4);
   auto accept = [&](unsigned i) {
    const auto& in = b.info;
    return !multiplied(in[i]) || 0 == lig_comp(in[i]) ||
           (i == 0 || is_mark_glyph(in[i - 1]) || !multiplied(in[i - 1]) || lig_id(in[i]) != lig_id(in[i - 1]) ||
            lig_comp(in[i]) != lig_comp(in[i - 1]) + 1);
   };
   if (!find_mark_base(*this, accept, base_cov)) return false;
   const unsigned base = unsigned(last_base);
   const unsigned base_index = coverage_index(base_cov, b.info[base].codepoint);
   if (base_index == not_covered) return false;
   return mark_array_apply(*this, st.off16(8), mark_index, base_index, st.off16(10), st.u16(6), base);
  }
  case 5: { // Marca sobre ligadura
   if (st.u16(0) != 1) return false;
   const unsigned mark_index = coverage_index(st.off16(2), g);
   if (mark_index == not_covered) return false;
   const View lig_cov = st.off16(4);
   auto accept = [&](unsigned i) { return !multiplied(b.info[i]) || 0 == lig_comp(b.info[i]); };
   if (!find_mark_base(*this, accept, lig_cov)) return false;
   const unsigned base = unsigned(last_base);
   const unsigned lig_index = coverage_index(lig_cov, b.info[base].codepoint);
   if (lig_index == not_covered) return false;
   const View lig_array = st.off16(10);
   const View attach = lig_index < lig_array.fit(2, lig_array.u16(0), 2) ? lig_array.off16(2 + std::size_t(lig_index) * 2) : View{};
   const unsigned comp_count = attach.u16(0);
   if (!comp_count) return false;
   const unsigned base_id = lig_id(b.info[base]);
   const unsigned mark_id = lig_id(b.cur());
   const unsigned mark_comp = lig_comp(b.cur());
   const unsigned comp_index = base_id && base_id == mark_id && mark_comp > 0 ? std::min(comp_count, mark_comp) - 1 : comp_count - 1;
   return mark_array_apply(*this, st.off16(8), mark_index, comp_index, attach, st.u16(6), base);
  }
  case 6: { // Marca sobre marca
   if (st.u16(0) != 1) return false;
   const unsigned mark1_index = coverage_index(st.off16(2), g);
   if (mark1_index == not_covered) return false;
   auto& it = iter_input;
   it.reset_fast(b.idx);
   it.set_lookup_props(lookup_props & ~std::uint32_t(lf_ignore_flags));
   unsigned unsafe_from;
   if (!it.prev(&unsafe_from)) return false;
   if (!is_mark_glyph(b.info[it.idx])) return false;
   const unsigned j = it.idx;
   const unsigned id1 = lig_id(b.cur()), id2 = lig_id(b.info[j]);
   const unsigned comp1 = lig_comp(b.cur()), comp2 = lig_comp(b.info[j]);
   bool good = false;
   if (id1 == id2) good = id1 == 0 || comp1 == comp2;
   else good = (id1 > 0 && !comp1) || (id2 > 0 && !comp2);
   if (!good) return false;
   const unsigned mark2_index = coverage_index(st.off16(4), b.info[j].codepoint);
   if (mark2_index == not_covered) return false;
   return mark_array_apply(*this, st.off16(8), mark1_index, mark2_index, st.off16(10), st.u16(6), j);
  }
  case 7: return apply_context(*this, st);
  case 8: return apply_chain_context(*this, st);
  default: return false; // 3 (cursivo) llega en T7.3
 }
}

inline bool ApplyContext::apply_subtable(View st, unsigned type) {
 return table_index == 0 ? apply_gsub(st, type) : apply_gpos(st, type);
}

inline bool ApplyContext::apply_lookup_at_cursor(const LookupView& l) {
 const bool gpos = table_index == 1;
 for (std::size_t i = 0; i < l.subtables; ++i) {
  unsigned type;
  const View st = subtable_at(l, i, gpos, type);
  if (!st || !type) continue;
  if (apply_subtable(st, type)) return true;
 }
 return false;
}

inline bool ApplyContext::recurse(unsigned index) {
 if (nesting_left == 0) { buffer.successful = false; return false; }
 buffer.max_ops--;
 if (buffer.max_ops < 0) { buffer.successful = false; return false; }
 nesting_left--;
 const LookupView l = lookup_at(table, index, table_index == 1);
 const std::uint32_t saved_props = lookup_props;
 set_lookup_props(l.props);
 std::vector<unsigned> saved(8);
 saved.swap(match_positions);
 const bool ret = l.valid() && apply_lookup_at_cursor(l);
 set_lookup_props(saved_props);
 saved.swap(match_positions);
 nesting_left++;
 return ret;
}

} // namespace aether::rendering::text::shaping
