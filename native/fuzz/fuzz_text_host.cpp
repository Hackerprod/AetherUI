// T3.9: la cara danada entera por el host de texto de la ruta general, como la
// recibe el motor desde @font-face: alta, emparejamiento con negrita y cursiva
// sinteticas, composicion con kerning y reserva, metricas de linea y de
// decoracion, y mascaras (incluida la negrita sintetica, que rasteriza cuatro
// veces desplazado). Tambien las capas COLR y CPAL de la cara (emoji en color)
// y las secuencias de emoji (ZWJ, banderas, tonos de piel).
#include "fuzz_driver.h"
#include "../src/rendering/general/text_host.h"
#include <new>
#include <string>
#include <vector>
using aether::rendering::general::TextHost;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,std::size_t size) {
 if(!size||size>aether::rendering::text::max_font_bytes)return 0;
 try {
  TextHost host;
  if(host.add_font("Fuzz",400,std::vector<std::uint8_t>(data,data+size))!=TextHost::AddStatus::ok)return 0;
  host.set_kerning(true);
  const std::uint8_t a=data[size-1];
  for(const int weight:{400,700})for(const int style:{0,1}){
   auto* face=host.select("Fuzz",weight,style);
   if(!face)continue;
   const double px=4.0+a%60;
   (void)TextHost::line_metrics(*face,px);
   (void)TextHost::decoration_metrics(*face,px);
   const auto line=host.shape("AV To\xC3\x85\xC3\x86 fi \xE2\x9D\xA4\xEF\xB8\x8F \xF0\x9F\x98\x80",*face,px,"Fuzz",style);
   (void)host.shape("\xF0\x9F\xA7\x91\xE2\x80\x8D\xF0\x9F\x92\xBB\xF0\x9F\x87\xAA\xF0\x9F\x87\xB8\xF0\x9F\x91\x8B\xF0\x9F\x8F\xBD\xE2\x96\xB6\xEF\xB8\x8E",*face,px,"Fuzz",style);
   if(const auto* color=host.color_of(*face)) {
    aether::rendering::text::truetype::ColorGlyphs::Rgba8 rgba{};
    for(const auto& g:line.glyphs)for(const auto& layer:color->layers(g.glyph))(void)color->color(layer.palette,rgba);
    for(unsigned glyph=0;glyph<64;++glyph)(void)color->layers(std::uint16_t(glyph+a));
   }
   const auto inst=host.instance(*face,std::int32_t(px*64));
   if(!inst)continue;
   unsigned phase=a;
   for(const auto& g:line.glyphs)if(g.face==face&&g.drawable)(void)host.mask(*face,inst,g.glyph,(phase+=17)&63);
  }
 } catch(const std::bad_alloc&) {}
 return 0;
}
