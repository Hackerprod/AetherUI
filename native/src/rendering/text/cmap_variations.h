#pragma once
// Secuencias de variacion Unicode: subtabla `cmap` formato 14 (T3.7).
//
// Un selector de variacion (U+FE00..FE0F, U+E0100..E01EF, U+180B..180D y
// U+180F) pide una forma concreta del caracter anterior. La subtabla dice, por
// selector, que caracteres usan su glifo por defecto (el del cmap Unicode) y
// cuales tienen un glifo propio. Se lee con limites; una subtabla mal formada
// se descarta entera y la fuente sigue sirviendo sin variaciones.
#include <algorithm>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace aether::rendering::text::truetype {

class VariationMap final {
public:
 enum class Kind : std::uint8_t { none, default_glyph, glyph };
 struct Result { Kind kind{Kind::none}; std::uint16_t glyph{}; };
 static constexpr std::size_t max_selectors=256, max_entries=std::size_t(1)<<20;

 static bool selector(std::uint32_t cp) noexcept {
  return (cp>=0xFE00&&cp<=0xFE0F)||(cp>=0xE0100&&cp<=0xE01EF)||(cp>=0x180B&&cp<=0x180D)||cp==0x180F;
 }
 // nullptr si la fuente no trae formato 14 (o si esta mal formado: `malformed`).
 static std::shared_ptr<const VariationMap> read(std::span<const std::uint8_t> font,bool* malformed=nullptr) noexcept;

 Result find(std::uint32_t base,std::uint32_t selector)const noexcept {
  const auto it=std::lower_bound(selectors_.begin(),selectors_.end(),selector,[](const Selector& s,std::uint32_t v){return s.value<v;});
  if(it==selectors_.end()||it->value!=selector)return {};
  // Glifo propio primero: si un caracter aparece en las dos listas, manda el propio.
  const auto g0=glyphs_.begin()+it->glyphs_begin,g1=glyphs_.begin()+it->glyphs_end;
  const auto g=std::lower_bound(g0,g1,base,[](const Mapping& m,std::uint32_t v){return m.unicode<v;});
  if(g!=g1&&g->unicode==base)return {Kind::glyph,g->glyph};
  const auto d0=defaults_.begin()+it->defaults_begin,d1=defaults_.begin()+it->defaults_end;
  auto d=std::upper_bound(d0,d1,base,[](std::uint32_t v,const Span& s){return v<s.first;});
  if(d!=d0){--d;if(base<=d->last)return {Kind::default_glyph,0};}
  return {};
 }
 std::size_t selectors()const noexcept{return selectors_.size();}

private:
 struct Selector { std::uint32_t value; std::size_t defaults_begin,defaults_end,glyphs_begin,glyphs_end; };
 struct Span { std::uint32_t first,last; };
 struct Mapping { std::uint32_t unicode; std::uint16_t glyph; };
 std::vector<Selector> selectors_;
 std::vector<Span> defaults_;
 std::vector<Mapping> glyphs_;
};

namespace cmap_variations_detail {
struct Bad {};
struct Reader {
 std::span<const std::uint8_t> b;
 void range(std::size_t at,std::size_t n)const{if(at>b.size()||n>b.size()-at)throw Bad{};}
 std::uint32_t u8(std::size_t at)const{range(at,1);return b[at];}
 std::uint32_t u16(std::size_t at)const{range(at,2);return (std::uint32_t(b[at])<<8)|b[at+1];}
 std::uint32_t u24(std::size_t at)const{range(at,3);return (std::uint32_t(b[at])<<16)|(std::uint32_t(b[at+1])<<8)|b[at+2];}
 std::uint32_t u32(std::size_t at)const{range(at,4);return (u16(at)<<16)|u16(at+2);}
};
}

inline std::shared_ptr<const VariationMap> VariationMap::read(std::span<const std::uint8_t> font,bool* malformed) noexcept {
 using cmap_variations_detail::Reader;using cmap_variations_detail::Bad;
 if(malformed)*malformed=false;
 try {
  const Reader f{font};
  const auto tables=f.u16(4);
  std::size_t cmap=0,cmap_len=0;bool found=false;
  for(std::size_t i=0;i<tables;++i){
   const auto at=12+i*16;
   if(f.u32(at)!=0x636D6170u)continue; // 'cmap'
   if(found)throw Bad{};
   cmap=f.u32(at+8);cmap_len=f.u32(at+12);found=true;
  }
  if(!found)return nullptr;
  f.range(cmap,cmap_len);
  const Reader c{font.subspan(cmap,cmap_len)};
  const auto records=c.u16(2);
  std::size_t sub=0;found=false;
  for(std::size_t i=0;i<records;++i){
   const auto at=4+i*8;
   if(c.u16(at)!=0||c.u16(at+2)!=5)continue; // Unicode, secuencias de variacion
   sub=c.u32(at+4);found=true;break;
  }
  if(!found)return nullptr;
  if(c.u16(sub)!=14)throw Bad{};
  const auto length=c.u32(sub+2);
  c.range(sub,length);
  const Reader s{c.b.subspan(sub,length)};
  const auto count=s.u32(6);
  if(count>max_selectors)throw Bad{};
  s.range(10,std::size_t(count)*11);
  auto map=std::make_shared<VariationMap>();
  std::uint32_t previous=0;
  for(std::size_t i=0;i<count;++i){
   const auto at=10+i*11;
   Selector sel{s.u24(at),0,0,0,0};
   if(i&&sel.value<=previous)throw Bad{};
   previous=sel.value;
   if(sel.value>0x10FFFF)throw Bad{};
   sel.defaults_begin=map->defaults_.size();
   if(const auto off=s.u32(at+3)){
    const auto n=s.u32(off);
    s.range(off+4,std::size_t(n)*4);
    if(map->defaults_.size()+n>max_entries)throw Bad{};
    for(std::size_t r=0;r<n;++r){
     const auto first=s.u24(off+4+r*4),extra=s.u8(off+7+r*4);
     if(first+extra>0x10FFFF)throw Bad{};
     if(r&&first<=map->defaults_.back().last)throw Bad{};
     map->defaults_.push_back({first,first+extra});
    }
   }
   sel.defaults_end=map->defaults_.size();
   sel.glyphs_begin=map->glyphs_.size();
   if(const auto off=s.u32(at+7)){
    const auto n=s.u32(off);
    s.range(off+4,std::size_t(n)*5);
    if(map->glyphs_.size()+n>max_entries)throw Bad{};
    for(std::size_t r=0;r<n;++r){
     const auto unicode=s.u24(off+4+r*5);
     if(unicode>0x10FFFF||(r&&unicode<=map->glyphs_.back().unicode))throw Bad{};
     map->glyphs_.push_back({unicode,std::uint16_t(s.u16(off+7+r*5))});
    }
   }
   sel.glyphs_end=map->glyphs_.size();
   map->selectors_.push_back(sel);
  }
  return map;
 } catch(const Bad&) {if(malformed)*malformed=true;return nullptr;}
 catch(...) {if(malformed)*malformed=true;return nullptr;}
}

}
