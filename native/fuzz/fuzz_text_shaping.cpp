// T7.1 y T7.3: modelado OpenType propio (GSUB, GPOS, kern, marcas sin GPOS) sobre una fuente
// arbitraria. Las tablas de disposicion llegan del documento sin validar: cada lectura se
// acota a su tabla y los lookups se cortan por profundidad, operaciones y longitud. Se
// modelan varios textos (ligaduras, marcas, fracciones, ignorables) en LTR y RTL con
// varias escrituras; los glifos se reparten por toda la fuente para alcanzar mas lookups.
#include "fuzz_driver.h"
#include "../src/rendering/text/font_source.h"
#include "../src/rendering/text/shaping/ot_shaper.h"
#include <array>
#include <new>
#include <span>
#include <string_view>
#include <vector>
namespace sh = aether::rendering::text::shaping;

namespace {
struct SpreadGlyphs final : sh::GlyphSource {
 std::uint32_t n;
 explicit SpreadGlyphs(std::uint32_t count) : n(count) {}
 bool nominal_glyph(std::uint32_t u, std::uint32_t& g) const override {
  if (n < 2 || u == 0x2060) return false; // un caracter sin glifo, para la ruta de borrado
  g = 1 + std::uint32_t((std::uint64_t(u) * 2654435761u >> 7) % (n - 1));
  return true;
 }
 bool variation_glyph(std::uint32_t u, std::uint32_t vs, std::uint32_t& g) const override {
  if (vs != 0xFE0F) return false;
  return nominal_glyph(u ^ vs, g);
 }
};
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
 if (!size || size > aether::rendering::text::max_font_bytes) return 0;
 try {
  const sh::LayoutTables tables(std::span(data, size));
  const SpreadGlyphs font(tables.num_glyphs());
  static constexpr std::u32string_view texts[] = {
   U"office fluffy affine \u0066\u0301\u0069 AVATAR Te Wo",
   U"a\u0301\u0323 e\u0308\u0304 o\u031B\u0323\u0302 \u0391\u0301\u0345 \u0438\u0306 1\u20442 \u00BD",
   U"x\u200Dy\u200Cz\u00AD\u034F\u2060\uFE0F\U0001F600\U0001F3FB \u0627\u0644\u0639 (a[b]{c})",
   U"\u05D0\u05B8\u05BC \u0E01\u0E31\u0E49 \u2002\u2009\u3000 \U0001F1EA\U0001F1F8 12345 \u0301\u0301",
   // T7.3: union arabe con marcas modificadoras, lam-alef y tatweel; siriaco con el
   // signo de abreviatura (stch) y alaph final; tailandes y lao con SARA AM y tonos.
   U"\u0628\u0651\u064E\u0628\u0670\u0654\u0628 \u0644\u0627\u0640\u0628\u06DD\u0661 \u0628\u200D \u200D\u0628",
   U"\u070F\u0710\u0712\u0713\u0715 \u0710\u0717\u0710 \u0712\u0308\u0710 \u070F\u0712 \u0715\u0718",
   U"\u0E01\u0E48\u0E33 \u0E19\u0E49\u0E33\u0E33 \u0E4D\u0E33 \u0E81\u0EC8\u0EB3 \u0E33\u0E33\u0E48",
  };
  static constexpr std::uint32_t scripts[] = {sh::make_tag('l', 'a', 't', 'n'), sh::make_tag('g', 'r', 'e', 'k'),
                                              sh::make_tag('a', 'r', 'a', 'b'), sh::make_tag('h', 'e', 'b', 'r'),
                                              sh::make_tag('s', 'y', 'r', 'c'), sh::make_tag('t', 'h', 'a', 'i'),
                                              sh::make_tag('l', 'a', 'o', ' ')};
  std::vector<sh::ShapedGlyph> out;
  for (const std::uint32_t script : scripts)
   for (const bool rtl : {false, true}) {
    const sh::ShapePlan plan = sh::make_plan(tables, std::span(&script, 1), {}, rtl);
    for (const auto text : texts) {
     if (!sh::shape(tables, font, plan, std::span(text.data(), text.size()), {}, out)) continue;
     // Invariantes: cada glifo de salida pertenece a un grupo del texto.
     for (const auto& g : out) if (g.cluster >= text.size()) AETHER_FUZZ_TRAP();
    }
   }
 } catch (const std::bad_alloc&) {}
 return 0;
}
