#pragma once
// Glifos en color por capas: tablas COLR (version 0) y CPAL.
//
// Un glifo base de COLR se pinta como una lista de capas en orden, de abajo a
// arriba; cada capa es otro glifo de la misma fuente (contorno glyf normal)
// rellenado con un color de la paleta. El indice de paleta 0xFFFF es el color
// del texto (currentColor). Se usa la paleta 0 de CPAL, como DirectWrite por
// defecto.
//
// COLR version 1 (pinturas con degradados y composicion) no se lee: de una
// tabla version 1 solo se usan sus registros de version 0, que es lo que pinta
// tambien un lector de version 0. Una tabla mal formada se descarta entera y la
// cara se pinta en monocromo, como si no tuviera color.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace aether::rendering::text::truetype {

class ColorGlyphs final {
public:
 struct Layer { std::uint16_t glyph{}; std::uint16_t palette{}; };
 struct Rgba8 { std::uint8_t r{}, g{}, b{}, a{}; };
 static constexpr std::uint16_t foreground=0xFFFF;
 static constexpr std::size_t max_layers=65535;

 // nullptr si la fuente no trae COLR con capas (o la tabla no se puede leer).
 static std::shared_ptr<const ColorGlyphs> read(std::span<const std::uint8_t> font);

 // Capas del glifo, en orden de pintado; vacio si no es un glifo en color.
 std::span<const Layer> layers(std::uint16_t glyph)const noexcept {
  std::size_t lo=0,hi=bases_.size();
  while(lo<hi){const auto mid=(lo+hi)/2;if(bases_[mid].glyph<glyph)lo=mid+1;else hi=mid;}
  if(lo==bases_.size()||bases_[lo].glyph!=glyph)return {};
  return std::span<const Layer>(layers_).subspan(bases_[lo].first,bases_[lo].count);
 }
 // Color de una entrada de la paleta 0. false para foreground o un indice
 // fuera de la paleta (la capa se pinta entonces con el color del texto, como
 // hace DirectWrite con un indice que no existe).
 bool color(std::uint16_t palette,Rgba8& out)const noexcept {
  if(palette==foreground||palette>=palette_.size())return false;
  out=palette_[palette];return true;
 }
 std::size_t base_glyphs()const noexcept{return bases_.size();}
 std::size_t layer_records()const noexcept{return layers_.size();}
 std::size_t palette_entries()const noexcept{return palette_.size();}

private:
 struct Base { std::uint16_t glyph{}; std::uint32_t first{}; std::uint16_t count{}; };
 std::vector<Base> bases_;
 std::vector<Layer> layers_;
 std::vector<Rgba8> palette_;
};

namespace color_detail {
struct Bad {};
struct Reader {
 std::span<const std::uint8_t> b;
 void range(std::size_t at,std::size_t n)const{if(at>b.size()||n>b.size()-at)throw Bad{};}
 std::uint8_t u8(std::size_t at)const{range(at,1);return b[at];}
 std::uint16_t u16(std::size_t at)const{range(at,2);return std::uint16_t((std::uint16_t(b[at])<<8)|b[at+1]);}
 std::uint32_t u32(std::size_t at)const{range(at,4);return (std::uint32_t(b[at])<<24)|(std::uint32_t(b[at+1])<<16)|(std::uint32_t(b[at+2])<<8)|b[at+3];}
};
inline constexpr std::uint32_t tag(char a,char b,char c,char d) noexcept {
 return (std::uint32_t(std::uint8_t(a))<<24)|(std::uint32_t(std::uint8_t(b))<<16)|(std::uint32_t(std::uint8_t(c))<<8)|std::uint8_t(d);
}
// Tabla del directorio de un archivo TrueType u OpenType (no coleccion). Una
// tabla repetida o fuera del archivo invalida la busqueda.
inline bool find_table(const Reader& r,std::uint32_t name,Reader& out) {
 const auto count=r.u16(4);
 r.range(12,std::size_t(count)*16);
 bool found=false;
 for(std::size_t i=0;i<count;++i){
  const auto at=12+i*16;
  if(r.u32(at)!=name)continue;
  if(found)throw Bad{};
  const auto off=r.u32(at+8),len=r.u32(at+12);
  r.range(off,len);
  out=Reader{r.b.subspan(off,len)};found=true;
 }
 return found;
}
}

inline std::shared_ptr<const ColorGlyphs> ColorGlyphs::read(std::span<const std::uint8_t> font) {
 using namespace color_detail;
 try {
  const Reader file{font};
  Reader colr{},cpal{};
  if(!find_table(file,tag('C','O','L','R'),colr))return nullptr;
  auto out=std::make_shared<ColorGlyphs>();
  const auto version=colr.u16(0);
  if(version>1)return nullptr;
  const auto bases=colr.u16(2);
  const auto base_off=colr.u32(4),layer_off=colr.u32(8);
  const auto layers=colr.u16(12);
  if(!bases||!layers)return nullptr;
  colr.range(base_off,std::size_t(bases)*6);
  colr.range(layer_off,std::size_t(layers)*4);
  out->layers_.reserve(layers);
  for(std::size_t i=0;i<layers;++i){
   const auto at=layer_off+i*4;
   out->layers_.push_back({colr.u16(at),colr.u16(at+2)});
  }
  out->bases_.reserve(bases);
  for(std::size_t i=0;i<bases;++i){
   const auto at=base_off+i*6;
   const Base b{colr.u16(at),colr.u16(at+2),colr.u16(at+4)};
   if(!out->bases_.empty()&&b.glyph<=out->bases_.back().glyph)throw Bad{}; // ordenados y sin repetir
   if(std::size_t(b.first)+b.count>out->layers_.size())throw Bad{};
   if(b.count)out->bases_.push_back(b);
  }
  if(out->bases_.empty())return nullptr;
  // CPAL: sin paleta, toda capa va con el color del texto.
  if(find_table(file,tag('C','P','A','L'),cpal)) {
   const auto entries=cpal.u16(2),palettes=cpal.u16(4),records=cpal.u16(6);
   const auto records_off=cpal.u32(8);
   if(palettes&&entries) {
    const auto first=cpal.u16(12);
    if(std::size_t(first)+entries>records)throw Bad{};
    cpal.range(records_off,std::size_t(records)*4);
    out->palette_.reserve(entries);
    for(std::size_t i=0;i<entries;++i){
     const auto at=records_off+(std::size_t(first)+i)*4;
     out->palette_.push_back({cpal.u8(at+2),cpal.u8(at+1),cpal.u8(at),cpal.u8(at+3)}); // BGRA en el archivo
    }
   }
  }
  return out;
 } catch(const color_detail::Bad&) {
  return nullptr;
 }
}

} // namespace aether::rendering::text::truetype
