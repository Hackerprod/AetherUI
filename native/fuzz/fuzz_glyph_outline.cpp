// T3.9: decodificacion de glifos. Simples y compuestos (desplazamientos,
// matrices, USE_MY_METRICS, cajas de cabecera), con la profundidad y los
// limites agregados del lector. Se decodifican los primeros glifos y una
// muestra repartida por toda la fuente, con un tope por entrada.
#include "fuzz_driver.h"
#include "../src/rendering/text/truetype_outline.h"
#include <memory>
#include <new>
#include <variant>
#include <vector>
namespace tt=aether::rendering::text::truetype;
using aether::rendering::text::FontSource;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,std::size_t size) {
 if(!size||size>aether::rendering::text::max_font_bytes)return 0;
 try {
  const auto source=std::make_shared<const FontSource>(std::vector<std::uint8_t>(data,data+size));
  const auto fr=tt::ValidatedFace::create(source);
  const auto* face=std::get_if<std::shared_ptr<const tt::ValidatedFace>>(&fr);
  if(!face)return 0;
  const std::uint32_t n=(*face)->glyph_count();
  const std::uint32_t step=n>96?n/64:1;
  std::uint32_t decoded=0;
  for(std::uint32_t g=0;g<n&&decoded<160;g+=(g<32?1:step),++decoded){
   const auto r=(*face)->outline(g);
   if(const auto* o=std::get_if<std::shared_ptr<const tt::Outline>>(&r)){
    // Invariantes que el rasterizador da por buenas.
    for(const auto& c:(*o)->contours)if(c.first_segment+c.segment_count>(*o)->segments.size())AETHER_FUZZ_TRAP();
   }
  }
  (void)(*face)->outline(n); // fuera de rango: error, nunca lectura
 } catch(const std::bad_alloc&) {}
 return 0;
}
