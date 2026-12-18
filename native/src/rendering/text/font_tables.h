#pragma once
// Metricas completas de una fuente TrueType (T3.2 del roadmap del render propio).
//
// Lee, sin reservar memoria y con limites comprobados, lo que las tablas `head`,
// `hhea`, `OS/2` y `post` dicen de la fuente: linea (ascendente, descendente e
// interlineado en sus tres variantes), alturas de x y de mayusculas, subrayado,
// tachado, sub y superindices, angulo de cursiva, ancho fijo, peso y estilo.
// Todo en unidades de diseno; nada se estima aqui. Lo que la fuente no trae queda
// marcado como ausente (`has_*`) y es el llamador quien decide y declara la
// reserva (ver `decoration_metrics`).
//
// La metrica de linea elegida (`vertical`) sale de `read_vertical_metrics`, la
// misma funcion que ya usa el host de texto, para que no haya dos reglas.
#include "real_font_metrics.h"
#include <cmath>
#include <cstdint>
#include <span>
#include <variant>

namespace aether::rendering::text::truetype {

struct FontMetrics {
 std::uint16_t units_per_em{};
 std::uint16_t mac_style{}; // head.macStyle: bit 0 negrita, bit 1 cursiva
 // hhea. Descendente como en la tabla (normalmente negativo).
 std::int32_t hhea_ascender{}, hhea_descender{}, hhea_line_gap{};
 std::int32_t caret_slope_rise{}, caret_slope_run{};
 // OS/2
 bool has_os2{};
 std::uint16_t os2_version{}, weight_class{}, width_class{}, fs_selection{};
 std::int32_t typo_ascender{}, typo_descender{}, typo_line_gap{};
 std::uint32_t win_ascent{}, win_descent{};
 std::int32_t subscript_x_size{}, subscript_y_size{}, subscript_x_offset{}, subscript_y_offset{};
 std::int32_t superscript_x_size{}, superscript_y_size{}, superscript_x_offset{}, superscript_y_offset{};
 std::int32_t strikeout_size{}, strikeout_position{};
 bool has_x_height{}, has_cap_height{}; // OS/2 version >= 2
 std::int32_t x_height{}, cap_height{};
 // post
 bool has_post{};
 std::int32_t underline_position{}, underline_thickness{};
 std::int32_t italic_angle_16_16{}; // Fixed 16.16, grados, negativo = inclinada a la derecha
 bool fixed_pitch{};
 // Metrica de linea elegida con la regla documentada en real_font_metrics.h.
 FontVerticalMetrics vertical{};

 bool italic()const noexcept{return (has_os2&&(fs_selection&0x0001))||(mac_style&0x0002);}
 bool oblique()const noexcept{return has_os2&&os2_version>=4&&(fs_selection&0x0200);}
 bool bold()const noexcept{return (has_os2&&(fs_selection&0x0020))||(mac_style&0x0001);}
 double italic_angle()const noexcept{return double(italic_angle_16_16)/65536.0;}
};
using FontMetricsResult=std::variant<FontMetrics,BindingError>;

namespace font_tables_detail {
struct Reader {
 std::span<const std::uint8_t> b;
 void range(std::size_t at,std::size_t n)const{if(at>b.size()||n>b.size()-at)throw BindingError::malformed;}
 std::uint16_t u16(std::size_t at)const{range(at,2);return std::uint16_t((std::uint16_t(b[at])<<8)|b[at+1]);}
 std::int32_t s16(std::size_t at)const{const auto v=u16(at);return v<32768?std::int32_t(v):std::int32_t(v)-65536;}
 std::uint32_t u32(std::size_t at)const{range(at,4);return (std::uint32_t(b[at])<<24)|(std::uint32_t(b[at+1])<<16)|(std::uint32_t(b[at+2])<<8)|b[at+3];}
 Reader sub(std::size_t at,std::size_t n)const{range(at,n);return {b.subspan(at,n)};}
};
constexpr std::uint32_t tag(char a,char b,char c,char d){return (std::uint32_t(std::uint8_t(a))<<24)|(std::uint32_t(std::uint8_t(b))<<16)|(std::uint32_t(std::uint8_t(c))<<8)|std::uint32_t(std::uint8_t(d));}
// Busca una tabla en el directorio. Una etiqueta repetida es un error: no se
// elige una de las dos.
inline bool find_table(const Reader& r,std::uint32_t name,Reader& out){
 const auto count=r.u16(4);
 if(!count||count>max_tables)throw BindingError::malformed;
 r.range(12,std::size_t(count)*16);
 bool found=false;
 for(std::size_t i=0;i<count;++i){
  const auto at=12+i*16;
  if(r.u32(at)!=name)continue;
  if(found)throw BindingError::malformed;
  out=r.sub(r.u32(at+8),r.u32(at+12));found=true;
 }
 return found;
}
}

// `bytes` es el archivo entero (sfnt TrueType). Errores: `malformed` si una tabla
// presente esta truncada o es incoherente, `unsupported` si la version de OS/2 es
// desconocida o la metrica de linea no define una caja (lo mismo que
// read_vertical_metrics). Faltar OS/2 o post no es un error.
inline FontMetricsResult read_font_metrics(std::span<const std::uint8_t> bytes) noexcept {
 using namespace font_tables_detail;
 try {
  const Reader r{bytes};
  r.range(0,12);
  Reader head{},hhea{},os2{},post{};
  if(!find_table(r,tag('h','e','a','d'),head)||!find_table(r,tag('h','h','e','a'),hhea))return BindingError::malformed;
  FontMetrics m{};
  head.range(0,54);
  if(head.u32(12)!=0x5f0f3cf5)return BindingError::malformed;
  m.units_per_em=head.u16(18);
  if(m.units_per_em<16||m.units_per_em>16384)return BindingError::malformed;
  m.mac_style=head.u16(44);
  hhea.range(0,36);
  if(hhea.u32(0)!=0x00010000)return BindingError::malformed;
  m.hhea_ascender=hhea.s16(4);m.hhea_descender=hhea.s16(6);m.hhea_line_gap=hhea.s16(8);
  m.caret_slope_rise=hhea.s16(18);m.caret_slope_run=hhea.s16(20);
  if(find_table(r,tag('O','S','/','2'),os2)) {
   m.has_os2=true;
   m.os2_version=os2.u16(0);
   if(m.os2_version>5)return BindingError::unsupported;
   // Version 0 puede terminar en usLastCharIndex (68 bytes) o traer los campos
   // typo y win (78). Las demas versiones tienen longitud minima fija.
   constexpr std::size_t lengths[]{68,86,96,96,96,100};
   os2.range(0,lengths[m.os2_version]);
   m.weight_class=os2.u16(4);m.width_class=os2.u16(6);
   m.subscript_x_size=os2.s16(10);m.subscript_y_size=os2.s16(12);m.subscript_x_offset=os2.s16(14);m.subscript_y_offset=os2.s16(16);
   m.superscript_x_size=os2.s16(18);m.superscript_y_size=os2.s16(20);m.superscript_x_offset=os2.s16(22);m.superscript_y_offset=os2.s16(24);
   m.strikeout_size=os2.s16(26);m.strikeout_position=os2.s16(28);
   m.fs_selection=os2.u16(62);
   if(os2.b.size()>=78||m.os2_version>0) {
    m.typo_ascender=os2.s16(68);m.typo_descender=os2.s16(70);m.typo_line_gap=os2.s16(72);
    m.win_ascent=os2.u16(74);m.win_descent=os2.u16(76);
   }
   if(m.os2_version>=2) {
    m.x_height=os2.s16(86);m.cap_height=os2.s16(88);
    // Cero quiere decir "sin dato" en fuentes reales; se trata como ausente.
    m.has_x_height=m.x_height>0;m.has_cap_height=m.cap_height>0;
   }
  }
  if(find_table(r,tag('p','o','s','t'),post)) {
   post.range(0,32);
   const auto version=post.u32(0);
   if(version!=0x00010000&&version!=0x00020000&&version!=0x00025000&&version!=0x00030000&&version!=0x00040000)
    return BindingError::malformed;
   m.has_post=true;
   m.italic_angle_16_16=std::int32_t(post.u32(4));
   m.underline_position=post.s16(8);m.underline_thickness=post.s16(10);
   m.fixed_pitch=post.u32(12)!=0;
  }
  auto vertical=read_vertical_metrics(bytes,m.units_per_em);
  if(auto* e=std::get_if<BindingError>(&vertical))return *e;
  m.vertical=std::get<FontVerticalMetrics>(vertical);
  return m;
 } catch(BindingError e){return e;}
}

// Decoraciones de texto (T3.5) en pixeles de dispositivo, con Y hacia abajo y
// medidas desde la linea base. `offset` es la distancia de la linea base al
// borde superior de la linea de decoracion (positiva = por debajo).
struct DecorationLine { double offset{}, thickness{}; bool from_font{}; };
struct DecorationMetrics { DecorationLine underline, line_through, overline; };

// Regla:
//  - Subrayado: `post`. El grosor es underlineThickness y underlinePosition es
//    la distancia de la linea base al borde superior de la linea, negativa por
//    debajo (especificacion OpenType vigente, tabla post). FreeType lo lee como
//    el centro; aqui se sigue la especificacion.
//  - Tachado: OS/2 yStrikeoutSize y yStrikeoutPosition, que es el borde
//    superior de la linea por encima de la base.
//  - Linea superior: borde superior en el ascendente de la linea elegida, con
//    el grosor del subrayado (CSS no la define en la fuente).
// Reserva, solo si la fuente no trae el dato o trae grosor <= 0, y marcada con
// from_font=false: grosor = unidades por em / 14 (la regla de Blink para
// fuentes sin metrica), subrayado a 1/10 de em bajo la base, tachado centrado a
// 1/4 de em sobre la base o en la mitad de la altura de x si se conoce.
inline DecorationMetrics decoration_metrics(const FontMetrics& m,double size_px) noexcept {
 DecorationMetrics d{};
 if(!(size_px>0)||!m.units_per_em)return d;
 const double s=size_px/double(m.units_per_em);
 const double fallback_thickness=double(m.units_per_em)/14.0;
 const bool ul=m.has_post&&m.underline_thickness>0;
 const double ul_thickness=ul?double(m.underline_thickness):fallback_thickness;
 d.underline.thickness=ul_thickness*s;
 d.underline.offset=(ul?-double(m.underline_position):double(m.units_per_em)/10.0)*s;
 d.underline.from_font=ul;
 const bool st=m.has_os2&&m.strikeout_size>0;
 const double st_thickness=st?double(m.strikeout_size):ul_thickness;
 d.line_through.thickness=st_thickness*s;
 if(st)d.line_through.offset=-double(m.strikeout_position)*s;
 else {
  const double center=m.has_x_height?double(m.x_height)/2:double(m.units_per_em)/4;
  d.line_through.offset=-(center+st_thickness/2)*s;
 }
 d.line_through.from_font=st;
 d.overline.thickness=d.underline.thickness;
 d.overline.offset=-double(m.vertical.ascent)*s;
 d.overline.from_font=ul;
 return d;
}
}
