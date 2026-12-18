// T3.9: carga de fuente. Directorio, head/hhea/maxp/loca, cmap (formatos 4 y
// 12 y el 14 de variaciones), metricas de OS/2/post/hhea y kerning (kern y
// GPOS). Todo lo que el host de texto lee al anadir una cara.
#include "fuzz_driver.h"
#include "../src/rendering/text/truetype_cmap.h"
#include "../src/rendering/text/font_tables.h"
#include "../src/rendering/text/font_kerning.h"
#include "../src/rendering/text/cmap_variations.h"
#include <memory>
#include <new>
#include <span>
#include <variant>
#include <vector>
namespace tt=aether::rendering::text::truetype;
using aether::rendering::text::FontSource;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,std::size_t size) {
 if(!size||size>aether::rendering::text::max_font_bytes)return 0;
 try {
  const std::span<const std::uint8_t> bytes(data,size);
  (void)tt::read_font_metrics(bytes);
  if(const auto k=tt::Kerning::read(bytes)){
   std::uint16_t glyphs[8];std::int32_t advance[8]{};
   for(std::size_t i=0;i<8;++i)glyphs[i]=std::uint16_t(i<size?data[size-1-i]:i);
   (void)k->apply(glyphs,0,advance);
   (void)k->apply(glyphs,0x6c61746eu,advance); // 'latn'
  }
  bool bad=false;
  if(const auto v=tt::VariationMap::read(bytes,&bad)){(void)v->find(0x2764,0xFE0F);(void)v->find(0x41,0xFE00);}
  const auto source=std::make_shared<const FontSource>(std::vector<std::uint8_t>(bytes.begin(),bytes.end()));
  const auto fr=tt::ValidatedFace::create(source);
  const auto* face=std::get_if<std::shared_ptr<const tt::ValidatedFace>>(&fr);
  if(!face)return 0;
  const auto mr=tt::UnicodeMap::create(*face);
  if(const auto* map=std::get_if<std::shared_ptr<const tt::UnicodeMap>>(&mr)){
   for(const std::uint32_t cp:{0x20u,0x41u,0x61u,0xC5u,0x2764u,0xFFFFu,0x10000u,0x1F600u,0x10FFFFu})(void)(*map)->lookup(cp);
  }
 } catch(const std::bad_alloc&) {}
 return 0;
}
