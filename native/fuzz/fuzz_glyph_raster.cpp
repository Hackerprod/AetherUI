// T3.9: rasterizado. Contornos de la fuente danada a varios tamanos y fases,
// con y sin cursiva sintetica, por el nucleo comun (ruta general y HTML).
#include "fuzz_driver.h"
#include "../src/rendering/text/truetype_raster.h"
#include "../src/rendering/text/shaped_run.h"
#include <memory>
#include <new>
#include <variant>
#include <vector>
namespace tt=aether::rendering::text::truetype;
namespace text=aether::rendering::text;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,std::size_t size) {
 if(!size||size>text::max_font_bytes)return 0;
 try {
  const auto source=std::make_shared<const text::FontSource>(std::vector<std::uint8_t>(data,data+size));
  const auto fr=tt::ValidatedFace::create(source);
  const auto* face=std::get_if<std::shared_ptr<const tt::ValidatedFace>>(&fr);
  if(!face)return 0;
  // Tamano y fase salen de los ultimos bytes: el fuzzer tambien los mueve.
  const std::uint8_t a=data[size-1],b=size>1?data[size-2]:0;
  const std::int32_t sizes[]={1,7*64+13,16*64,(8+a%120)*64+(b&63),400*64};
  const std::uint32_t flags[]={tt::q1_unhinted,tt::q1_unhinted|tt::q1_synthetic_oblique};
  const std::uint32_t n=(*face)->glyph_count();
  const std::uint32_t step=n>24?n/16:1;
  std::uint32_t done=0;
  for(std::uint32_t g=0;g<n&&done<24;g+=(g<8?1:step),++done){
   const auto r=(*face)->outline(g);
   const auto* o=std::get_if<std::shared_ptr<const tt::Outline>>(&r);
   if(!o)continue;
   const auto s=sizes[(g+a)%5];const auto f=flags[(g^b)&1];
   const auto font=std::make_shared<const text::FontInstance>(source,0u,s,f);
   const auto out=tt::rasterize(*o,font,(a+g)&63,b&63);
   if(const auto* m=std::get_if<tt::RasterOutput>(&out)){
    if(m->mask&&m->mask->bytes.size()!=std::size_t(m->mask->stride)*m->mask->height)AETHER_FUZZ_TRAP();
   }
  }
 } catch(const std::bad_alloc&) {}
 return 0;
}
