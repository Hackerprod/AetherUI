#include "general_render.h"
#include "text_effects.h"
#include "../display_list_types.h"
#include "aether/rendering/preparation/public_geometry.hpp"
#include "../text/shaped_run.h"
#include "../text/glyph_mask_a8.h"
#include "../software/border_math.h"
#include "../html_ltr/image_registry.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <span>
#include <new>
#include <memory>
#include <optional>
#include <tuple>
#include <type_traits>
#include <variant>

namespace aether::rendering::general {
namespace {
namespace p = aether::rendering::preparation;
using p::Command;using p::ErrorCode;

// Estado de trabajo: comandos del snapshot con su origen en la lista publica.
struct Work {
 std::vector<Command> commands;
 std::vector<std::int32_t> origin;        // indice en la lista publica
 std::vector<std::int32_t> tag;           // aether_paint_command_tag_t de origen
 std::vector<float> spacing;              // letter-spacing (solo texto)
 Report* report{};
 // Primer texto cuya decoracion pasaria del limite de rellenos (indice publico y etiqueta).
 std::optional<std::pair<std::int32_t,std::int32_t>> decoration_limit;
 bool diagnostic{};
 // Pixeles de las imagenes de fondo por fuente (T4.6); nulo: se rechazan.
 const html_ltr::ImageRegistry* images{};
 // Trabajo de raster de las capas locales de los ambitos afines (T4.1).
 std::uint64_t extra_work{};
 // Resultados de ambitos afines del cuadro anterior en la misma superficie (T4.1).
 struct AffineCache* affine_cache{};
 // Sombras con desenfoque y textos con degradado ya calculados (T4.8, T4.5), y
 // el tamano de la superficie en la que se pinta esta lista.
 text_effects::Cache* effects{};
 int width{},height{};
 // T6.10: lado maximo de una capa afin que remuestrea el receptor (0: la CPU),
 // y si alguna se dejo sin remuestrear en este cuadro.
 int sink_affine{};
 bool used_sink_affine{};
 // Reserva las cuatro columnas a la vez: crecer origin/tag/spacing de uno en
 // uno costaba unas 60 reservas por cuadro en `interfaz` (T2.3).
 void reserve(std::size_t n) {commands.reserve(n);origin.reserve(n);tag.reserve(n);spacing.reserve(n);}
 void push(Command c,std::int32_t index,std::int32_t t,float ls=0) {
  commands.push_back(std::move(c));origin.push_back(index);tag.push_back(t);spacing.push_back(ls);
 }
 void erase(std::size_t i) {
  commands.erase(commands.begin()+std::ptrdiff_t(i));origin.erase(origin.begin()+std::ptrdiff_t(i));
  tag.erase(tag.begin()+std::ptrdiff_t(i));spacing.erase(spacing.begin()+std::ptrdiff_t(i));
 }
 void note(std::int32_t index,std::int32_t t,Reason why,Action action) noexcept {
  if(report->first_issue_index<0){report->first_issue_index=index;report->first_issue_tag=t;report->first_issue_reason=why;}
  ++report->issue_count;
  if(report->issues.size()<max_reported_issues){try{report->issues.push_back({index,t,why,action});}catch(...){}}
 }
 // Solo diagnostico: el comando se pinto distinto de lo pedido / no se pinto.
 void degraded(std::size_t i,Reason why) noexcept {++report->degraded;note(origin[i],tag[i],why,Action::approximated);}
 void dropped(std::int32_t index,std::int32_t t,Reason why) noexcept {++report->dropped;note(index,t,why,Action::omitted);}
 // El frame entero se rechaza por este comando.
 void rejected(std::int32_t index,std::int32_t t,Reason why) noexcept {note(index,t,why,Action::rejected);}
};
Reason from_code(ErrorCode code) noexcept {
 switch(code) {
 case ErrorCode::LIMIT_EXCEEDED: case ErrorCode::COMMAND_COUNT: return Reason::limit;
 case ErrorCode::NUMERIC_RANGE: return Reason::geometry_range;
 case ErrorCode::INVALID_PAYLOAD: return Reason::invalid_payload;
 default: return Reason::other;
 }
}
Reason from_tag(std::int32_t tag) noexcept {
 switch(tag) {
 case AETHER_PAINT_DRAW_TEXT_GRADIENT: return Reason::text_gradient;
 case AETHER_PAINT_DRAW_BACKGROUND_IMAGE: return Reason::background_image;
 case AETHER_PAINT_APPLY_BACKDROP_FILTER: return Reason::backdrop_filter;
 case AETHER_PAINT_DRAW_SCROLLBAR_CHROME: return Reason::scrollbar_chrome;
 default: return Reason::other;
 }
}
// Devuelve true si cambio algo: cada byte que no forma UTF-8 valido (incluidas
// formas largas, sustitutos y valores fuera de rango) se sustituye por U+FFFD.
bool sanitize_utf8(std::string& text) {
 std::string out;out.reserve(text.size());bool changed=false;
 const auto at=[&](std::size_t k){return static_cast<unsigned char>(text[k]);};
 for(std::size_t i=0;i<text.size();) {
  const unsigned char c=at(i);
  if(c<0x80){out.push_back(char(c));++i;continue;}
  const std::size_t n=c>=0xC2&&c<=0xDF?1:c>=0xE0&&c<=0xEF?2:c>=0xF0&&c<=0xF4?3:0;
  bool ok=n!=0&&n<text.size()-i;
  if(ok)for(std::size_t k=1;k<=n;++k)if(i+k>=text.size()||(at(i+k)&0xC0)!=0x80){ok=false;break;}
  if(ok) {
   const unsigned char second=at(i+1);
   if((c==0xE0&&second<0xA0)||(c==0xED&&second>0x9F)||(c==0xF0&&second<0x90)||(c==0xF4&&second>0x8F))ok=false;
  }
  if(ok){out.append(text,i,n+1);i+=n+1;}
  else {out.append("\xEF\xBF\xBD");++i;changed=true;}
 }
 if(changed)text=std::move(out);
 return changed;
}
std::size_t bounded_length(const char* s,std::size_t cap) noexcept {
 std::size_t n=0;while(n<cap&&s[n])++n;return n;
}
bool same_rect(p::Rect a,p::Rect b) noexcept {return a.x==b.x&&a.y==b.y&&a.width==b.width&&a.height==b.height;}
bool same_radii(p::Radii a,p::Radii b) noexcept {return std::memcmp(&a,&b,sizeof(a))==0;}
float min_radius(p::Radii r) noexcept {
 return std::min({r.top_left_x,r.top_left_y,r.top_right_x,r.top_right_y,r.bottom_left_x,r.bottom_left_y,r.bottom_right_x,r.bottom_right_y});
}
bool uniform(p::Radii r) noexcept {
 return r.top_left_x==r.top_left_y&&r.top_left_x==r.top_right_x&&r.top_left_x==r.top_right_y&&r.top_left_x==r.bottom_left_x&&
        r.top_left_x==r.bottom_left_y&&r.top_left_x==r.bottom_right_x&&r.top_left_x==r.bottom_right_y;
}
p::Radii all(float r) noexcept {return {r,r,r,r,r,r,r,r};}
// Radios desiguales que el kernel pinta exactos (T4.2): rellenos de color y
// recortes, si ya cumplen la regla de CSS (suma de radios vecinos no mayor que
// el lado; el motor los reduce). En diagnostico no se tocan.
bool exact_uneven(const p::Radii& q,p::Rect rect,bool supported) noexcept {
 if(!supported)return false;
 const double w=rect.width,h=rect.height,slack=1+1e-5;
 const float v[8]={q.top_left_x,q.top_left_y,q.top_right_x,q.top_right_y,q.bottom_right_x,q.bottom_right_y,q.bottom_left_x,q.bottom_left_y};
 for(float x:v)if(!(std::isfinite(x)&&x>=0))return false;
 return w>0&&h>0&&double(q.top_left_x)+q.top_right_x<=w*slack&&double(q.bottom_left_x)+q.bottom_right_x<=w*slack&&
        double(q.top_left_y)+q.bottom_left_y<=h*slack&&double(q.top_right_y)+q.bottom_right_y<=h*slack;
}
// Trazo con radios desiguales: el kernel ademas exige que las esquinas interiores
// (radio menos medio grosor, nunca negativo; recta si un radio es 0) quepan en
// el hueco. Si no caben, el diagnostico sigue aproximando con el radio menor.
bool stroke_inner_fits(const p::Radii& q,p::Rect rect,float width) noexcept {
 const double half=double(width)/2,w=double(rect.width)-2*half,h=double(rect.height)-2*half,slack=1+1e-5;
 if(!(w>0&&h>0))return true;
 const double x[4]={q.top_left_x,q.top_right_x,q.bottom_right_x,q.bottom_left_x},y[4]={q.top_left_y,q.top_right_y,q.bottom_right_y,q.bottom_left_y};
 double ix[4]{},iy[4]{};
 for(int k=0;k<4;++k)if(x[k]>0&&y[k]>0){ix[k]=std::max(x[k]-half,0.0);iy[k]=std::max(y[k]-half,0.0);}
 return ix[0]+ix[1]<=w*slack&&ix[3]+ix[2]<=w*slack&&iy[0]+iy[3]<=h*slack&&iy[1]+iy[2]<=h*slack;
}
// El kernel exige radio uniforme y 2r <= min(ancho, alto), salvo lo que admite
// exact_uneven. Devuelve true si cambio algo.
bool fit_radii(p::Radii& radii,p::Rect rect,bool diagnostic,bool uneven_supported=false) noexcept {
 if(!diagnostic&&!uniform(radii))return false; // estricto: el kernel lo rechazara
 if(!uniform(radii)&&exact_uneven(radii,rect,uneven_supported))return false;
 const float limit=std::max(0.f,std::min(rect.width,rect.height)/2);
 float r=uniform(radii)?radii.top_left_x:min_radius(radii);
 if(!(r>=0))r=0;
 bool changed=!uniform(radii);
 // Radio mayor que el permitido: CSS lo reduce de forma proporcional; con radio
 // uniforme eso equivale a recortar, asi que no cuenta como degradacion.
 if(r>limit)r=limit;
 const auto fitted=all(r);
 const bool differs=!same_radii(fitted,radii);
 radii=fitted;
 return changed&&differs;
}

// Direccion unitaria y paradas ordenadas de un degradado publico con dos o mas
// paradas (rellenos y texto).
void normalize_gradient(const aether_linear_gradient& g,p::LinearGradientFill& fill) {
 const double norm=std::hypot(double(g.direction_x),double(g.direction_y));
 if(norm>0&&std::isfinite(norm)){fill.direction_x=float(g.direction_x/norm);fill.direction_y=float(g.direction_y/norm);}
 else {fill.direction_x=0;fill.direction_y=1;}
 // El motor entrega seno y coseno en float: un gradiente de 90deg llega con una
 // componente de ~4e-8 en vez de 0. Se ajusta al eje exacto (lo que CSS pide), y
 // asi el rasterizador puede tratarlo como puramente horizontal o vertical.
 constexpr float axis_epsilon=1e-6f;
 if(std::abs(fill.direction_y)<=axis_epsilon&&fill.direction_x!=0){fill.direction_y=0;fill.direction_x=fill.direction_x>0?1.f:-1.f;}
 else if(std::abs(fill.direction_x)<=axis_epsilon&&fill.direction_y!=0){fill.direction_x=0;fill.direction_y=fill.direction_y>0?1.f:-1.f;}
 bool positioned=false;
 for(int k=0;k<g.stop_count;++k)if(g.stops[k].has_position||g.stops[k].offset!=0)positioned=true;
 float previous=0;
 for(int k=0;k<g.stop_count;++k) {
  float offset=positioned?g.stops[k].offset:float(k)/float(g.stop_count-1);
  if(!std::isfinite(offset))offset=previous;
  offset=std::clamp(offset,previous,1.f);previous=offset;
  fill.stops.push_back({offset,g.stops[k].color});
 }
}

// ---- 1. Lista publica -> comandos del snapshot ------------------------------
std::optional<p::Error> capture(aether_display_list_t list,Work& w) {
 const auto& source=list->commands;
 if(source.size()>p::max_commands)return p::Error{ErrorCode::COMMAND_COUNT};
 w.report->commands=std::uint32_t(source.size());
 w.reserve(source.size());
 std::vector<bool> scroll_emitted;
 std::size_t bytes=0;
 const auto fail=[&](ErrorCode code,std::size_t i,Reason why=Reason::none) {
  w.rejected(std::int32_t(i),std::int32_t(source[i].tag),why==Reason::none?from_code(code):why);
  return p::Error{code,i,int(source[i].tag)};
 };
 for(std::size_t i=0;i<source.size();++i) {
  const auto& c=source[i];const auto index=std::int32_t(i),tag=std::int32_t(c.tag);
  std::optional<Command> made;float spacing=0;Reason approximated=Reason::none;
  // Geometria publica comun a los dos traductores (T1.4).
  switch(c.tag) {
  AETHER_PUBLIC_GEOMETRY_CASES:
   p::translate_public_geometry(c,[&made](auto&& command){made=std::move(command);});
   break;
  case AETHER_PAINT_DRAW_TEXT:
  case AETHER_PAINT_DRAW_TEXT_SHADOW:
  case AETHER_PAINT_DRAW_TEXT_GRADIENT: {
   // Los tres comparten el prefijo text/rect/font_family/font_size/font_weight/text_align.
   const auto& d=c.data.draw_text;
   if(!d.text){if(!w.diagnostic)return fail(ErrorCode::INVALID_PAYLOAD,i);w.dropped(index,tag,Reason::invalid_payload);continue;}
   const auto length=bounded_length(d.text,p::max_text_bytes+1);
   if(length>p::max_text_bytes)return fail(ErrorCode::LIMIT_EXCEEDED,i);
   if(!length)continue; // nada que pintar
   std::string family(d.font_family,bounded_length(d.font_family,sizeof(d.font_family)-1));
   if(family.empty())family="sans-serif";
   std::string text(d.text,length);
   // Diagnostico: bytes sueltos se pintan como U+FFFD en vez de perder la linea.
   if(w.diagnostic&&sanitize_utf8(text))approximated=Reason::text_invalid_utf8;
   // ABI 0.51: font-style y decoracion, al final de las tres estructuras.
   const auto [font_style,decoration]=c.tag==AETHER_PAINT_DRAW_TEXT?std::pair{d.font_style,d.decoration}:
    c.tag==AETHER_PAINT_DRAW_TEXT_SHADOW?std::pair{c.data.draw_text_shadow.font_style,c.data.draw_text_shadow.decoration}:
    std::pair{c.data.draw_text_gradient.font_style,c.data.draw_text_gradient.decoration};
   const auto unit=[](float v){return std::isfinite(v)&&v>=0&&v<=1;};
   const auto& dc=decoration.color;
   if(font_style<0||font_style>2||(decoration.lines&~UINT32_C(7))||decoration.style<0||decoration.style>4||
      !unit(dc.r)||!unit(dc.g)||!unit(dc.b)||!unit(dc.a)) {
    if(!w.diagnostic)return fail(ErrorCode::INVALID_PAYLOAD,i);
    w.dropped(index,tag,Reason::invalid_payload);continue;
   }
   aether_text_decoration deco=decoration;
   if(!std::isfinite(deco.thickness)||deco.thickness<0)deco.thickness=0;
   if(deco.lines&&deco.style==AETHER_TEXT_DECORATION_STYLE_WAVY) {
    // La linea ondulada necesita un trazo curvo que el rasterizador no tiene.
    if(!w.diagnostic)return fail(ErrorCode::UNSUPPORTED_TAG,i,Reason::text_decoration);
    deco.style=AETHER_TEXT_DECORATION_STYLE_SOLID;approximated=Reason::text_decoration;
   }
   if(c.tag==AETHER_PAINT_DRAW_TEXT) {
    spacing=d.letter_spacing;
    made=p::Text{std::move(text),d.rect,std::move(family),d.font_size,d.font_weight,d.text_align,d.color,d.wrap?AETHER_TRUE:AETHER_FALSE,std::nullopt,font_style,deco};
   } else if(c.tag==AETHER_PAINT_DRAW_TEXT_SHADOW) {
    const auto& s=c.data.draw_text_shadow;spacing=s.letter_spacing;
    made=p::TextShadow{std::move(text),s.rect,std::move(family),s.font_size,s.font_weight,s.text_align,s.shadow,s.wrap?AETHER_TRUE:AETHER_FALSE,std::nullopt,font_style,deco};
   } else {
    // T4.5: el degradado va con el texto y se resuelve con sus glifos
    // (resolve_text). Su caja es el rectangulo del texto.
    const auto& g=c.data.draw_text_gradient;spacing=g.letter_spacing;
    if(g.gradient.stop_count<2||std::size_t(g.gradient.stop_count)>p::max_gradient_stops||!g.gradient.stops) {
     if(!w.diagnostic)return fail(ErrorCode::LIMIT_EXCEEDED,i,Reason::text_gradient);
     w.dropped(index,tag,Reason::text_gradient);continue;
    }
    // Sin area no hay degradado: no pinta nada, como en los otros backends.
    if(g.rect.width==0||g.rect.height==0)continue;
    auto fill=std::make_shared<p::LinearGradientFill>();
    fill->rect=fill->gradient_rect=g.rect;fill->opacity=g.opacity;
    normalize_gradient(g.gradient,*fill);
    if(const auto error=p::validate_command(Command{*fill},bytes)) {
     if(!w.diagnostic)return fail(*error,i);
     w.dropped(index,tag,from_code(*error));continue;
    }
    p::Text shaped{std::move(text),g.rect,std::move(family),g.font_size,g.font_weight,g.text_align,p::Color{0,0,0,1},AETHER_FALSE,std::nullopt,font_style,deco};
    shaped.gradient=std::move(fill);
    made=std::move(shaped);
   }
   break;
  }
  case AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT: {
   const auto& d=c.data.fill_rounded_rect_gradient;const auto& g=d.gradient;
   if(g.stop_count<2||std::size_t(g.stop_count)>p::max_gradient_stops||!g.stops) {
    if(!w.diagnostic)return fail(ErrorCode::LIMIT_EXCEEDED,i,Reason::gradient_stops);
    w.dropped(index,tag,Reason::gradient_stops);continue;
   }
   p::LinearGradientFill fill;fill.rect=d.rect;fill.gradient_rect=d.gradient_rect;fill.radii=d.radii;fill.opacity=d.opacity;
   normalize_gradient(g,fill);
   made=std::move(fill);break;
  }
  case AETHER_PAINT_FILL_BORDER_SIDE: {
   // Lados consecutivos del mismo borde forman un grupo (un comando del kernel).
   p::BorderGroup group;const auto& first=c.data.fill_border_side;
   group.outer=first.outer_rect;group.inner=first.inner_rect;group.outer_radii=first.outer_radii;group.inner_radii=first.inner_radii;
   std::size_t j=i;bool invalid=false;
   for(;j<source.size()&&j<i+4&&source[j].tag==AETHER_PAINT_FILL_BORDER_SIDE;++j) {
    const auto& s=source[j].data.fill_border_side;
    if(!same_rect(s.outer_rect,group.outer)||!same_rect(s.inner_rect,group.inner)||
       !same_radii(s.outer_radii,group.outer_radii)||!same_radii(s.inner_radii,group.inner_radii))break;
    if(s.side<0||s.side>3){invalid=true;++j;break;}
    if(group.sides[std::size_t(s.side)].present)break;
    group.sides[std::size_t(s.side)]={true,s.style,s.color};
   }
   if(invalid||j==i){if(!w.diagnostic)return fail(ErrorCode::INVALID_PAYLOAD,i);w.dropped(index,tag,Reason::invalid_payload);i=std::max(j,i+1)-1;continue;}
   i=j-1;made=group;break;
  }
  case AETHER_PAINT_PUSH_SCROLL_OFFSET: {
   // La lista publica no lleva el desplazamiento vivo: se pinta en (0,0).
   const auto id=c.data.push_scroll_offset.scroll_container_id;
   const bool ok=id>0;scroll_emitted.push_back(ok);
   if(!ok)continue;
   made=p::PushScroll{id,0,0};break;
  }
  case AETHER_PAINT_POP_SCROLL_OFFSET: {
   if(scroll_emitted.empty())return fail(ErrorCode::STACK_UNDERFLOW,i);
   const bool ok=scroll_emitted.back();scroll_emitted.pop_back();
   if(!ok)continue;
   made=p::PopScroll{};break;
  }
  case AETHER_PAINT_DRAW_BACKGROUND_IMAGE: {
   // T4.6: el motor ya resuelve posicion, tamano y repeticion en teselas
   // (has_resolved_geometry, recortadas al area de pintado); aqui solo faltan
   // los pixeles de la fuente. Sin ellos, o sin geometria, se rechaza con motivo.
   const auto& d=c.data.draw_background_image;
   std::shared_ptr<const p::DecodedImage> image;
   if(w.images&&d.has_resolved_geometry&&d.source)image=w.images->find(d.source);
   if(!image){if(!w.diagnostic)return fail(ErrorCode::UNSUPPORTED_TAG,i,Reason::background_image);w.dropped(index,tag,Reason::background_image);continue;}
   const auto positive=[](aether_rectf r){return std::isfinite(r.x)&&std::isfinite(r.y)&&std::isfinite(r.width)&&std::isfinite(r.height)&&r.width>0&&r.height>0;};
   if(!positive(d.source_rect)||!positive(d.destination_rect)||!std::isfinite(d.opacity)||d.opacity<0||d.opacity>1) {
    if(!w.diagnostic)return fail(ErrorCode::INVALID_PAYLOAD,i);
    w.dropped(index,tag,Reason::invalid_payload);continue;
   }
   // El motor calcula el origen en float: una tesela recortada puede pasarse
   // del borde de la imagen por redondeo (6.0000005 en una de 6). Se recorta
   // el origen a la imagen y el destino en la misma proporcion; lo que queda
   // fuera no tiene pixeles que pintar.
   aether_rectf src=d.source_rect,dst=d.destination_rect;
   {
    const double iw=image->width,ih=image->height;
    const double sx0=src.x,sy0=src.y,sx1=double(src.x)+src.width,sy1=double(src.y)+src.height;
    const double cx0=std::max(sx0,0.0),cy0=std::max(sy0,0.0),cx1=std::min(sx1,iw),cy1=std::min(sy1,ih);
    if(!(cx1>cx0&&cy1>cy0))continue;
    if(cx0!=sx0||cy0!=sy0||cx1!=sx1||cy1!=sy1) {
     const double kx=double(dst.width)/(sx1-sx0),ky=double(dst.height)/(sy1-sy0);
     const double dx0=dst.x+(cx0-sx0)*kx,dy0=dst.y+(cy0-sy0)*ky,dx1=dst.x+(cx1-sx0)*kx,dy1=dst.y+(cy1-sy0)*ky;
     src={float(cx0),float(cy0),float(cx1-cx0),float(cy1-cy0)};
     // float(cx1-cx0) puede volver a pasarse por redondeo: se ajusta hacia abajo.
     while(double(src.x)+src.width>iw)src.width=std::nextafter(src.width,0.0f);
     while(double(src.y)+src.height>ih)src.height=std::nextafter(src.height,0.0f);
     dst={float(dx0),float(dy0),float(dx1-dx0),float(dy1-dy0)};
     if(!(src.width>0&&src.height>0&&dst.width>0&&dst.height>0))continue;
    }
   }
   made=p::Image{dst,src,d.opacity,std::move(image)};
   break;
  }
  case AETHER_PAINT_APPLY_BACKDROP_FILTER: {
   // T4.9: el motor ya resolvio las longitudes a px. Una cadena vacia (none) no
   // pinta nada; una longitud sin resolver, o mas pasos de los admitidos, no se
   // puede pintar.
   const auto& d=c.data.apply_backdrop_filter;
   if(d.filters.count==0)continue;
   bool valid=d.filters.count>0&&d.filters.items;
   p::BackdropFilter filter{d.rect,d.radii,{}};
   if(valid&&d.filters.count<=std::int32_t(p::max_filter_steps))for(std::int32_t k=0;k<d.filters.count;++k) {
    const auto& s=d.filters.items[k];const auto& l=s.length_amount;
    if(s.kind==AETHER_BACKDROP_FILTER_BLUR) {
     valid=valid&&(l.unit==AETHER_CSS_UNIT_PX||l.unit==AETHER_CSS_UNIT_LINEAR)&&l.linear_percent==0&&l.linear_em==0&&l.linear_rem==0&&l.linear_vw==0&&l.linear_vh==0;
     filter.steps.push_back({s.kind,l.value});
    } else filter.steps.push_back({s.kind,s.scalar_amount});
   }
   if(!valid||d.filters.count>std::int32_t(p::max_filter_steps)) {
    const auto code=valid?ErrorCode::LIMIT_EXCEEDED:ErrorCode::INVALID_PAYLOAD;
    if(!w.diagnostic)return fail(code,i);
    w.dropped(index,tag,from_code(code));continue;
   }
   made=std::move(filter);break;
  }
  case AETHER_PAINT_DRAW_SCROLLBAR_CHROME:
   if(!w.diagnostic)return fail(ErrorCode::UNSUPPORTED_TAG,i,from_tag(tag));
   w.dropped(index,tag,from_tag(tag));continue;
  default: return fail(ErrorCode::UNKNOWN_TAG,i);
  }
  if(w.diagnostic) {
   // Saneado minimo para que un payload raro no tumbe el frame entero.
   if(auto* t=std::get_if<p::Text>(&*made))t->font_weight=std::clamp(t->font_weight,1,1000);
   if(auto* t=std::get_if<p::TextShadow>(&*made))t->font_weight=std::clamp(t->font_weight,1,1000);
   if(auto* clip=std::get_if<p::PushClip>(&*made)){clip->rect.width=std::max(0.f,clip->rect.width);clip->rect.height=std::max(0.f,clip->rect.height);}
  }
  if(const auto error=p::validate_command(*made,bytes)) {
   const bool scope=std::holds_alternative<p::PushClip>(*made)||std::holds_alternative<p::PushTransform>(*made)||
                    std::holds_alternative<p::PushScroll>(*made)||std::holds_alternative<p::BeginChunk>(*made);
   if(!w.diagnostic||scope||*error==ErrorCode::LIMIT_EXCEEDED)return fail(*error,i);
   w.dropped(index,tag,from_code(*error));continue;
  }
  w.push(std::move(*made),index,tag,spacing);
  if(approximated!=Reason::none)w.degraded(w.commands.size()-1,approximated);
 }
 if(!scroll_emitted.empty())return p::Error{ErrorCode::UNCLOSED_SCOPE};
 return {};
}

// ---- 2. Reescrituras: las exactas siempre, las aproximadas solo en diagnostico --
bool translation(const p::Matrix& m) noexcept {return m.m11==1&&m.m12==0&&m.m21==0&&m.m22==1;}
// Borde uniforme (mismo color y grosor, estilo solido) -> trazo redondeado exacto.
std::optional<p::Stroke> as_stroke(const p::BorderGroup& g) noexcept {
 const double t[4]{double(g.inner.y)-g.outer.y,double(g.outer.x)+g.outer.width-g.inner.x-g.inner.width,
                   double(g.outer.y)+g.outer.height-g.inner.y-g.inner.height,double(g.inner.x)-g.outer.x};
 for(int s=0;s<4;++s) {
  if(!g.sides[std::size_t(s)].present||g.sides[std::size_t(s)].style!=AETHER_BORDER_STYLE_SOLID)return {};
  if(std::abs(t[s]-t[0])>1e-4||!(t[s]>0))return {};
  const auto& a=g.sides[std::size_t(s)].color;const auto& b=g.sides[0].color;
  if(a.r!=b.r||a.g!=b.g||a.b!=b.b||a.a!=b.a)return {};
 }
 const float half=float(t[0]/2);
 p::Stroke stroke;stroke.rect={g.outer.x+half,g.outer.y+half,g.outer.width-2*half,g.outer.height-2*half};
 if(!(stroke.rect.width>0)||!(stroke.rect.height>0))return {};
 const float outer=uniform(g.outer_radii)?g.outer_radii.top_left_x:min_radius(g.outer_radii);
 float r=std::max(0.f,outer-half);
 r=std::min(r,std::min(stroke.rect.width,stroke.rect.height)/2);
 stroke.radii=all(r);stroke.stroke_width=float(t[0]);stroke.color=g.sides[0].color;
 return stroke;
}
// Borde por lado con radios que el kernel pinta exacto (T4.2, quinto paso):
// lados solidos (y discontinuos, octavo paso) y radios exteriores e interiores
// que caben. El kernel vuelve a comprobarlo; esto solo evita aproximarlo en
// diagnostico antes de tiempo.
bool rounded_group_paintable(const p::BorderGroup& g) noexcept {
 const auto caps=software::capabilities();
 if(!caps.rounded_borders||!caps.rounded_shapes)return false;
 for(const auto& side:g.sides)if(side.present&&side.style!=AETHER_BORDER_STYLE_SOLID&&
  !(side.style==AETHER_BORDER_STYLE_DASHED&&caps.rounded_dashed_borders)&&
  !(software::border_math::layered(side.style)&&caps.rounded_layered_borders)&&
  !(side.style==AETHER_BORDER_STYLE_DOTTED&&caps.rounded_dotted_borders))return false;
 return exact_uneven(g.outer_radii,g.outer,true)&&(g.inner.width<=0||g.inner.height<=0||exact_uneven(g.inner_radii,g.inner,true));
}
// Borde general -> un relleno recto por lado (pierde ingletes y discontinuo).
void as_fills(const p::BorderGroup& g,std::vector<Command>& out) {
 const float ol=g.outer.x,ot=g.outer.y,orr=g.outer.x+g.outer.width,ob=g.outer.y+g.outer.height;
 const float il=g.inner.x,it=g.inner.y,ir=g.inner.x+g.inner.width,ib=g.inner.y+g.inner.height;
 const p::Rect rects[4]{{ol,ot,orr-ol,it-ot},{ir,it,orr-ir,ib-it},{ol,ib,orr-ol,ob-ib},{ol,it,il-ol,ib-it}};
 for(int s=0;s<4;++s) if(g.sides[std::size_t(s)].present&&rects[s].width>0&&rects[s].height>0&&g.sides[std::size_t(s)].color.a>0)
  out.push_back(p::Fill{rects[s],all(0),g.sides[std::size_t(s)].color});
}
// ---- 1b. Aplanado de escalas ---------------------------------------------------
// El kernel solo acepta traslaciones. Una escala uniforme (transform: scale(1.02),
// zoom de un hover) se puede pintar de forma exacta sin tocar el kernel: se
// aplica aqui a la geometria de cada comando del ambito (rectangulos, radios,
// grosores, sombras y tamano de fuente) y el PUSH_TRANSFORM queda como identidad.
// Las traslaciones sueltas se dejan al kernel, igual que antes.
// Una matriz que no es escala uniforme ni traslacion (rotacion, sesgo, escala
// distinta por eje) abre un ambito afin que pinta paint_affine (T4.1).
struct Similarity { double s{1},tx{},ty{}; bool active{}; };
bool uniform_scale(const p::Matrix& m) noexcept {
 return std::isfinite(m.m11)&&std::isfinite(m.dx)&&std::isfinite(m.dy)&&m.m12==0&&m.m21==0&&m.m11==m.m22&&m.m11>0;
}
// Matriz que aplica m y despues la similaridad k (x' = x*m11 + y*m21 + dx).
p::Matrix compose(const p::Matrix& m,const Similarity& k) noexcept {
 return {float(k.s*m.m11),float(k.s*m.m12),float(k.s*m.m21),float(k.s*m.m22),float(k.s*double(m.dx)+k.tx),float(k.s*double(m.dy)+k.ty)};
}
p::Rect scaled(p::Rect r,const Similarity& k) noexcept {
 return {float(double(r.x)*k.s+k.tx),float(double(r.y)*k.s+k.ty),float(double(r.width)*k.s),float(double(r.height)*k.s)};
}
p::Radii scaled(p::Radii r,const Similarity& k) noexcept {
 const auto f=[&](float v){return float(double(v)*k.s);};
 return {f(r.top_left_x),f(r.top_left_y),f(r.top_right_x),f(r.top_right_y),f(r.bottom_right_x),f(r.bottom_right_y),f(r.bottom_left_x),f(r.bottom_left_y)};
}
void scale_shadow(aether_shadow& s,const Similarity& k) noexcept {
 s.offset_x=float(s.offset_x*k.s);s.offset_y=float(s.offset_y*k.s);s.blur_radius=float(s.blur_radius*k.s);s.spread_radius=float(s.spread_radius*k.s);
}
// La escala de dispositivo de la superficie (1.25, 1.5, 2...) entra por el mismo
// camino: es una escala uniforme que envuelve la lista entera.
void flatten(Work& w,Similarity initial) {
 std::vector<Similarity> stack;Similarity current=initial;
 for(std::size_t i=0;i<w.commands.size();++i) {
  auto& command=w.commands[i];
  if(auto* push=std::get_if<p::PushTransform>(&command)) {
   stack.push_back(current);
   const auto& m=push->matrix;
   std::optional<Similarity> inner;
   if(uniform_scale(m)){if(current.active||m.m11!=1)inner=Similarity{double(m.m11),double(m.dx),double(m.dy),true};}
   else if(!translation(m)) {
    // T4.1: ambito afin (rotacion, sesgo, escala por eje). Lo pinta aparte
    // paint_affine. La similaridad exterior se compone en su matriz y su
    // contenido se queda en coordenadas locales, sin aplanar.
    if(current.active)push->matrix=compose(m,current);
    current=Similarity{};
    continue;
   }
   if(!inner)continue; // traslacion fuera de un ambito escalado
   current={current.s*inner->s,current.s*inner->tx+current.tx,current.s*inner->ty+current.ty,true};
   push->matrix=p::identity;
   continue;
  }
  if(std::holds_alternative<p::PopTransform>(command)){if(!stack.empty()){current=stack.back();stack.pop_back();}continue;}
  if(!current.active||(current.s==1&&current.tx==0&&current.ty==0))continue;
  const auto& k=current;
  if(auto* fill=std::get_if<p::Fill>(&command)){fill->rect=scaled(fill->rect,k);fill->radii=scaled(fill->radii,k);}
  else if(auto* stroke=std::get_if<p::Stroke>(&command)){stroke->rect=scaled(stroke->rect,k);stroke->radii=scaled(stroke->radii,k);stroke->stroke_width=float(stroke->stroke_width*k.s);}
  else if(auto* gradient=std::get_if<p::LinearGradientFill>(&command)){gradient->rect=scaled(gradient->rect,k);gradient->gradient_rect=scaled(gradient->gradient_rect,k);gradient->radii=scaled(gradient->radii,k);}
  else if(auto* clip=std::get_if<p::PushClip>(&command)){clip->rect=scaled(clip->rect,k);clip->radii=scaled(clip->radii,k);}
  else if(auto* shadow=std::get_if<p::BoxShadow>(&command)){shadow->rect=scaled(shadow->rect,k);shadow->radii=scaled(shadow->radii,k);scale_shadow(shadow->shadow,k);}
  else if(auto* border=std::get_if<p::BorderGroup>(&command)){border->outer=scaled(border->outer,k);border->inner=scaled(border->inner,k);border->outer_radii=scaled(border->outer_radii,k);border->inner_radii=scaled(border->inner_radii,k);}
  else if(auto* text=std::get_if<p::Text>(&command)){text->rect=scaled(text->rect,k);text->font_size=float(text->font_size*k.s);text->decoration.thickness=float(text->decoration.thickness*k.s);w.spacing[i]=float(w.spacing[i]*k.s);
   if(text->gradient){auto copy=std::make_shared<p::LinearGradientFill>(*text->gradient);copy->rect=copy->gradient_rect=text->rect;text->gradient=std::move(copy);}}
  else if(auto* text_shadow=std::get_if<p::TextShadow>(&command)){text_shadow->rect=scaled(text_shadow->rect,k);text_shadow->font_size=float(text_shadow->font_size*k.s);text_shadow->decoration.thickness=float(text_shadow->decoration.thickness*k.s);scale_shadow(text_shadow->shadow,k);w.spacing[i]=float(w.spacing[i]*k.s);}
  else if(auto* image=std::get_if<p::Image>(&command)){image->destination=scaled(image->destination,k);}
  else if(auto* filter=std::get_if<p::BackdropFilter>(&command)){
   filter->rect=scaled(filter->rect,k);filter->radii=scaled(filter->radii,k);
   for(auto& s:filter->steps)if(s.kind==AETHER_BACKDROP_FILTER_BLUR)s.amount=float(s.amount*k.s);
  }
 }
}

// ---- 2. Normalizacion -----------------------------------------------------------
// El kernel rechaza geometria fuera de +-65536 px. Un rectangulo sin radios se
// puede recortar a una caja mucho mayor que cualquier superficie (8192 px) sin
// cambiar un solo pixel visible.
constexpr float far_limit=30000;
// Desenfoque de una sombra de texto, en px de dispositivo: el mismo tope que su
// desplazamiento. El coste no crece con el (text_effects::blur).
constexpr float max_text_blur=8192;
bool far(p::Rect r) noexcept {
 return !(std::abs(r.x)<=far_limit&&std::abs(r.y)<=far_limit&&std::abs(r.x+r.width)<=far_limit&&std::abs(r.y+r.height)<=far_limit);
}
p::Rect near(p::Rect r) noexcept {
 const float l=std::clamp(r.x,-far_limit,far_limit),t=std::clamp(r.y,-far_limit,far_limit);
 const float right=std::clamp(r.x+r.width,-far_limit,far_limit),bottom=std::clamp(r.y+r.height,-far_limit,far_limit);
 return {l,t,std::max(0.f,right-l),std::max(0.f,bottom-t)};
}
void normalize(Work& w) {
 for(std::size_t i=0;i<w.commands.size();++i) {
  auto& command=w.commands[i];
  if(w.diagnostic) {
   if(auto* fill=std::get_if<p::Fill>(&command);fill&&far(fill->rect)){fill->rect=near(fill->rect);if(min_radius(fill->radii)!=0||!uniform(fill->radii)){fill->radii=all(0);w.degraded(i,Reason::geometry_range);}}
   else if(auto* clip=std::get_if<p::PushClip>(&command);clip&&far(clip->rect)){clip->rect=near(clip->rect);if(min_radius(clip->radii)!=0||!uniform(clip->radii)){clip->radii=all(0);w.degraded(i,Reason::geometry_range);}}
   else if(auto* gradient=std::get_if<p::LinearGradientFill>(&command);gradient&&far(gradient->rect)&&!far(gradient->gradient_rect)){gradient->rect=near(gradient->rect);if(min_radius(gradient->radii)!=0||!uniform(gradient->radii)){gradient->radii=all(0);w.degraded(i,Reason::geometry_range);}}
  }
  if(auto* fill=std::get_if<p::Fill>(&command)) {if(fit_radii(fill->radii,fill->rect,w.diagnostic,software::capabilities().non_uniform_fills))w.degraded(i,Reason::nonuniform_radii);}
  else if(auto* filter=std::get_if<p::BackdropFilter>(&command)) {if(fit_radii(filter->radii,filter->rect,w.diagnostic,software::capabilities().non_uniform_fills))w.degraded(i,Reason::nonuniform_radii);}
  else if(auto* gradient=std::get_if<p::LinearGradientFill>(&command)) {if(fit_radii(gradient->radii,gradient->rect,w.diagnostic,software::capabilities().non_uniform_gradients))w.degraded(i,Reason::nonuniform_radii);}
  else if(auto* stroke=std::get_if<p::Stroke>(&command)) {
   if(w.diagnostic&&stroke->stroke_width>0&&(stroke->rect.width==0||stroke->rect.height==0)) {
    // Linea central degenerada: el kernel la rechaza. Se pinta como relleno del grosor.
    const float half=stroke->stroke_width/2;
    command=p::Fill{{stroke->rect.x-half,stroke->rect.y-half,stroke->rect.width+2*half,stroke->rect.height+2*half},all(0),stroke->color};
    w.degraded(i,Reason::stroke_degenerate);
   } else if(fit_radii(stroke->radii,stroke->rect,w.diagnostic,software::capabilities().non_uniform_strokes&&stroke_inner_fits(stroke->radii,stroke->rect,stroke->stroke_width)))w.degraded(i,Reason::nonuniform_radii);
  } else if(auto* clip=std::get_if<p::PushClip>(&command)) {if(fit_radii(clip->radii,clip->rect,w.diagnostic,software::capabilities().non_uniform_clips))w.degraded(i,Reason::nonuniform_radii);}
  else if(auto* transform=std::get_if<p::PushTransform>(&command)) {
   if(w.diagnostic&&!translation(transform->matrix)) {
    const auto& m=transform->matrix;
    transform->matrix={1,0,0,1,std::isfinite(m.dx)?m.dx:0,std::isfinite(m.dy)?m.dy:0};w.degraded(i,Reason::transform);
   }
  } else if(auto* shadow=std::get_if<p::BoxShadow>(&command)) {
   auto& s=shadow->shadow;
   if(!w.diagnostic)continue;
   if(s.inset||shadow->rect.width>8192||shadow->rect.height>8192||std::abs(s.offset_x)>8192||std::abs(s.offset_y)>8192||std::abs(s.spread_radius)>8192) {
    w.dropped(w.origin[i],w.tag[i],s.inset?Reason::box_shadow_inset:Reason::box_shadow_range);w.erase(i--);continue;
   }
   Reason changed=Reason::none;
   if(s.blur_radius>64){s.blur_radius=64;changed=Reason::box_shadow_range;}
   if(s.blur_radius>0&&s.blur_radius<software::capabilities().shadow_min_blur){s.blur_radius=0;changed=Reason::box_shadow_range;}
   // T4.2: el kernel pinta la sombra exterior con radios si caben en la caja;
   // si no caben, o sin la capacidad, el diagnostico la deja rectangular.
   if((min_radius(shadow->radii)!=0||!uniform(shadow->radii))&&!exact_uneven(shadow->radii,shadow->rect,software::capabilities().rounded_shadows)){shadow->radii=all(0);changed=Reason::box_shadow_rounded;}
   if(changed!=Reason::none)w.degraded(i,changed);
  } else if(auto* text_shadow=std::get_if<p::TextShadow>(&command)) {
   const auto& s=text_shadow->shadow;
   if(w.diagnostic&&(s.inset||s.spread_radius!=0||s.blur_radius>max_text_blur||std::abs(s.offset_x)>8192||std::abs(s.offset_y)>8192)) {
    w.dropped(w.origin[i],w.tag[i],(s.inset||s.spread_radius!=0||s.blur_radius>max_text_blur)?Reason::text_shadow_blur:Reason::geometry_range);w.erase(i--);continue;
   }
  } else if(auto* border=std::get_if<p::BorderGroup>(&command)) {
   const bool rounded=min_radius(border->outer_radii)!=0||!uniform(border->outer_radii)||min_radius(border->inner_radii)!=0||!uniform(border->inner_radii);
   if(!rounded)continue;
   const auto stroke=as_stroke(*border);
   // El trazo es exacto con radio uniforme mayor que medio grosor; con uno menor
   // su esquina exterior saldria recta. Lo demas lo pinta el kernel como grupo.
   const bool exact=stroke&&uniform(border->outer_radii)&&
    (border->outer_radii.top_left_x==0||border->outer_radii.top_left_x>stroke->stroke_width/2);
   if(exact){command=*stroke;continue;}
   if(rounded_group_paintable(*border))continue;
   if(stroke){if(w.diagnostic){command=*stroke;w.degraded(i,Reason::border_rounded);}}
   else if(w.diagnostic){border->outer_radii=all(0);border->inner_radii=all(0);w.degraded(i,Reason::border_rounded);}
  }
 }
}

// ---- 3. Resolucion de texto ---------------------------------------------------
struct Displacement {
 std::vector<std::pair<double,double>> transforms;double tx{},ty{};
 std::vector<std::pair<double,double>> scrolls;double sx{},sy{};
 // Espejo exacto de la acumulacion del kernel (transform) y de prepare (scroll).
 void apply(const Command& c) {
  if(const auto* push=std::get_if<p::PushTransform>(&c)){transforms.emplace_back(tx,ty);tx+=double(push->matrix.dx);ty+=double(push->matrix.dy);}
  else if(std::holds_alternative<p::PopTransform>(c)){if(!transforms.empty()){tx=transforms.back().first;ty=transforms.back().second;transforms.pop_back();}}
  else if(const auto* scroll=std::get_if<p::PushScroll>(&c)){scrolls.emplace_back(sx,sy);sx-=scroll->x;sy-=scroll->y;}
  else if(std::holds_alternative<p::PopScroll>(c)){if(!scrolls.empty()){sx=scrolls.back().first;sy=scrolls.back().second;scrolls.pop_back();}}
 }
 double x()const noexcept{return tx+sx;}
 double y()const noexcept{return ty+sy;}
};
struct Placed { std::shared_ptr<const text::ShapedRun> run; float baseline{}; TextHost::RunColor color{}; };
struct TextInput { const std::string* text; p::Rect rect; const std::string* family; float font_size; std::int32_t weight,align; float spacing; double extra_x,extra_y; std::int32_t style{}; };
// Convierte una linea en uno o mas runs (uno por cara) ya colocados en la
// rejilla de dispositivo: linea base en pixel entero, pluma en cuartos de pixel.
// Memoria de trabajo de `place` que se conserva entre lineas del mismo cuadro,
// para no reservar y hacer crecer los mismos vectores en cada comando de texto.
struct PlaceScratch {
 struct Pending { TextHost::Face* face{}; std::vector<text::Glyph> glyphs; std::vector<std::int64_t> at; TextHost::RunColor color{}; };
 std::vector<Pending> runs; std::size_t used{};
 std::vector<std::int64_t> at;
 std::vector<std::shared_ptr<const text::GlyphMaskA8>> tiles;
};
bool place(TextHost& host,const TextInput& in,double dx,double dy,std::int32_t& size_26_6,
           TextHost::LineGeometry& geometry,std::vector<Placed>& out,PointerSet& seen,
           std::vector<std::shared_ptr<const text::GlyphMaskA8>>& masks,Report& report,PlaceScratch& scratch,
           const text_effects::PixelBox& visible,bool& tiled,
           std::vector<std::shared_ptr<const text::GlyphMaskA8>>* line_masks=nullptr) {
 if(!std::isfinite(in.font_size)||in.font_size<=0||in.font_size>4096)return false;
 size_26_6=std::int32_t(std::clamp<long>(std::lround(double(in.font_size)*64),1,4096L*64));
 const double size=double(size_26_6)/64;
 auto* primary=host.select(*in.family,in.weight,in.style);
 if(!primary)return false;
 auto line=host.shape(*in.text,*primary,size,*in.family,in.style);
 report.missing_glyphs+=line.missing;
 const double spacing=std::isfinite(in.spacing)?double(in.spacing):0;
 const double width=line.width+spacing*double(line.glyphs.size());
 const auto metrics=TextHost::line_metrics(*primary,size);
 // Regla del host Direct2D: la linea ocupa rect.height; si el rect es mucho mas
 // alto que la linea natural (o vacio) se alinea arriba.
 const double pitch=double(in.rect.height);
 const double relative=(pitch<=0||pitch>4*metrics.natural())?metrics.ascent:TextHost::baseline_for(metrics,pitch);
 double start=double(in.rect.x);
 if(in.align==AETHER_TEXT_ALIGN_CENTER)start+=(double(in.rect.width)-width)/2;
 else if(in.align==AETHER_TEXT_ALIGN_END||in.align==AETHER_TEXT_ALIGN_RIGHT)start+=double(in.rect.width)-width;
 // Destino en 26.6: X en cuartos de pixel, linea base en pixel entero.
 const std::int64_t origin_x=std::llround((start+dx+in.extra_x)*4)*16;
 const std::int64_t baseline_y=std::llround(double(in.rect.y)+dy+in.extra_y+relative)*64;
 // Geometria para las decoraciones (T3.5), en pixeles de dispositivo.
 geometry.x=start+dx+in.extra_x;geometry.width=width;geometry.baseline=double(baseline_y/64);
 geometry.decoration=TextHost::decoration_metrics(*primary,size);
 // Lo que el kernel calculara como origen del run (rejilla 1/64 mas cercana).
 const float run_baseline=float(std::clamp(relative,0.0,65536.0));
 const float absolute=in.rect.y+run_baseline;
 const std::int64_t kernel_x=std::llround((double(in.rect.x)+dx+in.extra_x)*64);
 const std::int64_t kernel_y=std::llround((double(absolute)+dy+in.extra_y)*64);
 const aether_text_metrics_t run_metrics{float(std::clamp(width,0.0,65536.0)),
  float(std::clamp(std::max(metrics.natural(),double(run_baseline)),0.0,65536.0)),run_baseline};
 auto& runs=scratch.runs;scratch.used=0;
 double pen=0;
 for(const auto& g:line.glyphs) {
  // Desplazamiento del modelado (marcas): X en cuartos de pixel como la pluma;
  // Y en pixel entero, para que la mascara conserve la fase vertical 0.
  const std::int64_t at=origin_x+std::llround((pen+g.offset_x)*4)*16;
  const std::int64_t rise=std::llround(g.offset_y)*64;
  pen+=g.advance+spacing;
  const auto fresh_run=[&](TextHost::RunColor color)->PlaceScratch::Pending&{
   if(scratch.used==runs.size())runs.emplace_back();
   auto& fresh=runs[scratch.used++];fresh.face=g.face;fresh.glyphs.clear();fresh.at.clear();fresh.color=color;
   return fresh;
  };
  const auto clamped_rise=std::int32_t(std::clamp<std::int64_t>(rise,-65536LL*64,65536LL*64));
  // Glifo en color (COLR version 0): una capa por run, en orden, cada una con
  // el color de su paleta o, la capa 0xFFFF, con el del texto. Un glifo base
  // sin capas o una cara sin COLR se pintan como siempre, con el del texto.
  if(const auto* color=host.color_of(*g.face)) if(const auto layers=color->layers(g.glyph);!layers.empty()) {
   for(const auto& layer:layers) {
    TextHost::RunColor c{};
    text::truetype::ColorGlyphs::Rgba8 rgba{};
    if(color->color(layer.palette,rgba))c={true,float(rgba.r)/255.f,float(rgba.g)/255.f,float(rgba.b)/255.f,float(rgba.a)/255.f};
    auto& run=fresh_run(c);
    run.glyphs.push_back({layer.glyph,g.cluster,0,0,0,clamped_rise});run.at.push_back(at);
   }
   continue;
  }
  if(!g.drawable)continue;
  if(scratch.used==0||runs[scratch.used-1].face!=g.face||runs[scratch.used-1].color.set)fresh_run({});
  auto& current=runs[scratch.used-1];
  current.glyphs.push_back({g.glyph,g.cluster,0,0,0,clamped_rise});current.at.push_back(at);
 }
 for(std::size_t r=0;r<scratch.used;++r) {
  auto& pending=runs[r];
  auto font=host.instance(*pending.face,size_26_6);
  std::vector<text::Glyph> kept;kept.reserve(pending.glyphs.size());
  auto& at=scratch.at;at.clear();std::uint32_t painted=0;
  const auto use=[&](std::shared_ptr<const text::GlyphMaskA8> mask) {
   if(line_masks&&(line_masks->empty()||line_masks->back()!=mask))line_masks->push_back(mask);
   if(seen.insert(mask.get()))masks.push_back(std::move(mask));
  };
  for(std::size_t k=0;k<pending.glyphs.size();++k) {
   const auto phase=unsigned(((pending.at[k]%64)+64)%64);
   auto mask=host.mask(*pending.face,font,std::uint16_t(pending.glyphs[k].id),phase);
   if(!mask) {
    // Letra grande: sus baldosas visibles son glifos en el mismo sitio, sin avance.
    const std::int64_t gx=(pending.at[k]-std::int64_t(phase))/64,gy=baseline_y/64-std::int64_t(pending.glyphs[k].offset_y)/64;
    const auto edge=[](std::int64_t v){return std::int32_t(std::clamp<std::int64_t>(v,-(1<<28),1<<28));};
    auto& tiles=scratch.tiles;tiles.clear();
    if(!host.mask_tiles(*pending.face,font,std::uint16_t(pending.glyphs[k].id),phase,
        {edge(visible.l-gx),edge(visible.t-gy),edge(visible.r-gx),edge(visible.b-gy)},tiles)){++report.missing_glyphs;continue;}
    tiled=true;++painted;
    for(auto& tile:tiles){auto g=pending.glyphs[k];g.id=tile->glyph_id;kept.push_back(g);at.push_back(pending.at[k]);use(std::move(tile));}
    continue;
   }
   ++painted;use(std::move(mask));
   kept.push_back(pending.glyphs[k]);at.push_back(pending.at[k]);
  }
  report.glyphs+=painted;
  if(kept.empty())continue;
  const std::int64_t first=at.front();
  for(std::size_t k=0;k<kept.size();++k) {
   const auto offset_x=first-kernel_x,offset_y=kernel_y-baseline_y+std::int64_t(kept[k].offset_y);
   const auto advance=k+1<kept.size()?at[k+1]-at[k]:0;
   if(std::abs(offset_x)>65536LL*64||std::abs(offset_y)>65536LL*64||std::abs(advance)>65536LL*64)return false;
   kept[k].offset_x=std::int32_t(offset_x);kept[k].offset_y=std::int32_t(offset_y);kept[k].advance_x=std::int32_t(advance);
  }
  out.push_back({std::make_shared<const text::ShapedRun>(std::move(font),*in.text,std::move(kept),run_metrics),absolute,pending.color});
 }
 return true;
}
// Clave de una linea colocada: todas las entradas de `place`, en bytes.
void line_key(std::string& key,const TextInput& in,double dx,double dy) {
 key.clear();
 key.append(*in.text);key.push_back('\0');key.append(*in.family);key.push_back('\0');
 const auto raw=[&](const auto& v){key.append(reinterpret_cast<const char*>(&v),sizeof(v));};
 raw(in.rect.x);raw(in.rect.y);raw(in.rect.width);raw(in.rect.height);
 raw(in.font_size);raw(in.weight);raw(in.align);raw(in.spacing);raw(in.extra_x);raw(in.extra_y);raw(dx);raw(dy);raw(in.style);
}
// Lineas de decoracion de una linea de texto ya colocada (T3.5) como rellenos
// rectangulares, en el espacio del contenido (el kernel les suma el mismo
// desplazamiento que al texto). Grosor y posicion se ajustan a pixel entero de
// dispositivo, como hacen Chrome y DirectWrite para que la linea salga nitida:
// grosor = max(1, round(grosor)), y el borde superior se redondea; el tachado
// conserva su centro. `over` = false pinta subrayado y linea superior, true el
// tachado. Devuelve false si el patron necesitaria demasiados rellenos.
inline constexpr std::size_t max_decoration_pieces=4096;
bool decorate(Work& out,const aether_text_decoration& d,p::Color color,const TextHost::LineGeometry& g,
              double dx,double dy,std::int32_t origin,std::int32_t tag,bool over) {
 const double x0=std::round(g.x),x1=std::round(g.x+std::max(0.0,g.width));
 if(!(x1>x0)||!std::isfinite(g.baseline))return true;
 std::vector<p::Rect> pieces;std::vector<bool> round_dot;
 const auto line=[&](const text::truetype::DecorationLine& m,int which) {
  const double font=std::max(m.thickness,0.0);
  const double t=std::max(1.0,std::round(d.thickness>0?double(d.thickness):font));
  double top=std::round(g.baseline+m.offset+(which==2?(font-t)/2:0.0));
  std::vector<double> tops{top};
  if(d.style==AETHER_TEXT_DECORATION_STYLE_DOUBLE) {
   // Dos lineas del grosor pedido con un hueco igual: la segunda se aleja del
   // texto (abajo el subrayado, arriba la linea superior); el tachado se reparte.
   if(which==0)tops={top,top+2*t}; else if(which==1)tops={top,top-2*t}; else tops={top-t,top+t};
  }
  for(const double y:tops) {
   if(d.style==AETHER_TEXT_DECORATION_STYLE_DOTTED||d.style==AETHER_TEXT_DECORATION_STYLE_DASHED) {
    // Punteado: puntos de diametro t cada 2t (redondos desde 3 px). Discontinuo:
    // trazos de 3t con huecos de 3t, el patron de los bordes dashed.
    const bool dot=d.style==AETHER_TEXT_DECORATION_STYLE_DOTTED;
    const double on=dot?t:3*t,pitch=dot?2*t:6*t;
    for(double x=x0;x<x1;x+=pitch) {
     if(pieces.size()>=max_decoration_pieces)return false;
     pieces.push_back({float(x-dx),float(y-dy),float(std::min(on,x1-x)),float(t)});round_dot.push_back(dot&&t>=3&&x+on<=x1);
    }
   } else {pieces.push_back({float(x0-dx),float(y-dy),float(x1-x0),float(t)});round_dot.push_back(false);}
  }
  return true;
 };
 if(!over) {
  if((d.lines&AETHER_TEXT_DECORATION_UNDERLINE)&&!line(g.decoration.underline,0))return false;
  if((d.lines&AETHER_TEXT_DECORATION_OVERLINE)&&!line(g.decoration.overline,1))return false;
 } else if((d.lines&AETHER_TEXT_DECORATION_LINE_THROUGH)&&!line(g.decoration.line_through,2))return false;
 for(std::size_t k=0;k<pieces.size();++k)
  out.push(p::Fill{pieces[k],all(round_dot[k]?pieces[k].height/2:0.f),color},origin,tag);
 return true;
}
// Tinta de una linea ya colocada: cada glifo con su mascara en el pixel de
// dispositivo donde lo pondria el kernel (la misma cuenta: origen y pluma en
// 26.6 y la fase de cada glifo). x: origen de los runs; y: lo que se suma a su
// linea base.
text_effects::Ink line_ink(const std::vector<Placed>& placed,std::span<const std::shared_ptr<const text::GlyphMaskA8>> masks,double x,double y) {
 using Key=std::tuple<const void*,std::uint32_t,unsigned,unsigned>;
 std::vector<std::pair<Key,const text::GlyphMaskA8*>> index;index.reserve(masks.size());
 for(const auto& m:masks)index.push_back({{m->font.get(),m->glyph_id,m->phase_x,m->phase_y},m.get()});
 std::sort(index.begin(),index.end());
 text_effects::Ink ink;
 const auto floor64=[](std::int64_t n){return n/64-(n%64<0);};
 for(const auto& run:placed) {
  std::int64_t pen_x=std::llround(x*64),pen_y=std::llround((double(run.baseline)+y)*64);
  for(const auto& g:run.run->glyphs) {
   const auto gx=pen_x+g.offset_x,gy=pen_y-g.offset_y;const auto ix=floor64(gx),iy=floor64(gy);
   const Key key{run.run->font.get(),g.id,unsigned(gx-ix*64),unsigned(gy-iy*64)};
   const auto found=std::lower_bound(index.begin(),index.end(),key,[](const auto& a,const Key& b){return a.first<b;});
   if(found!=index.end()&&found->first==key&&found->second->width) {
    const auto& m=*found->second;
    ink.glyphs.push_back({&m,int(std::clamp<std::int64_t>(ix+m.bearing_left,-(1<<28),1<<28)),int(std::clamp<std::int64_t>(iy-m.bearing_top,-(1<<28),1<<28))});
   }
   pen_x+=g.advance_x;pen_y-=g.advance_y;
  }
 }
 return ink;
}
// Pinta la linea `command` (una sombra con desenfoque o un texto con degradado)
// desde su tinta. La sombra queda como una sombra sin desenfoque cuyos glifos
// son sus baldosas; el degradado, como imagenes alineadas a pixel. Las lineas de
// decoracion entran en la tinta, salvo que lleven un color propio. Devuelve
// false si una decoracion necesita demasiados trozos: se omite, como en decorate.
template<class AddMask>
bool paint_text_effect(Work& out,const Command& command,const std::vector<Placed>& placed,const text_effects::Ink& glyphs,std::int32_t size_26_6,
                       const TextHost::LineGeometry& geometry,double dx,double dy,std::int32_t origin,std::int32_t tag,AddMask&& add_mask) {
 const auto* t=std::get_if<p::Text>(&command);const auto* sh=std::get_if<p::TextShadow>(&command);
 const text_effects::PixelBox surface{0,0,out.width,out.height};
 const auto& decoration=t?t->decoration:sh->decoration;
 bool fits=true;
 text_effects::Ink under,over; // subrayado y linea superior; tachado
 if(decoration.lines) {
  for(const bool top:{false,true}) {
   Work pieces;
   if(!decorate(pieces,decoration,p::Color{},geometry,dx,dy,origin,tag,top)){fits=false;continue;}
   for(const auto& c:pieces.commands) {
    const auto& f=std::get<p::Fill>(c);
    const int l=int(std::lround(double(f.rect.x)+dx)),y=int(std::lround(double(f.rect.y)+dy));
    (top?over:under).pieces.push_back({{l,y,l+int(std::lround(f.rect.width)),y+int(std::lround(f.rect.height))},f.radii.top_left_x>0});
   }
  }
 }
 const bool own_color=decoration.color.a>0&&(t||decoration.color.r!=sh->shadow.color.r||decoration.color.g!=sh->shadow.color.g||
                                             decoration.color.b!=sh->shadow.color.b||decoration.color.a!=sh->shadow.color.a);
 text_effects::Ink ink=glyphs;
 if(!own_color){ink.pieces=std::move(under.pieces);ink.pieces.insert(ink.pieces.end(),over.pieces.begin(),over.pieces.end());}
 const auto soften=[&](const text_effects::Ink& what,p::Color color) {
  if(!(color.a>0))return;
  const auto effect=text_effects::shadow(what,double(sh->shadow.blur_radius)/2,size_26_6,surface,out.effects);
  if(!effect)return;
  out.extra_work+=effect->work;
  if(effect->shadow.empty())return;
  const auto extent=what.bounds();
  // Un solo run con las baldosas como glifos, en el origen que calculara el
  // kernel para esta sombra sin desplazamiento.
  auto copy=*sh;copy.shadow.offset_x=copy.shadow.offset_y=copy.shadow.blur_radius=0;copy.shadow.color=color;copy.decoration={};
  copy.font_size=float(size_26_6)/64.f;copy.wrap=AETHER_FALSE;
  // Sin glifos a la vista (una letra grande) aun puede verse su subrayado.
  const auto metrics=placed.empty()?aether_text_metrics_t{0,0,0}:placed.front().run->metrics;const float baseline=copy.rect.y+metrics.baseline;
  const std::int64_t kx=std::llround((double(copy.rect.x)+dx)*64),ky=std::llround((double(baseline)+dy)*64);
  std::vector<text::Glyph> tiles;tiles.reserve(effect->shadow.size());
  for(const auto& tile:effect->shadow) {
   const std::int64_t ox=std::int64_t(extent.l+tile.x)*64-kx,oy=ky-std::int64_t(extent.t+tile.y)*64;
   if(std::abs(ox)>65536LL*64||std::abs(oy)>65536LL*64)continue; // muy lejos de cualquier superficie
   tiles.push_back({tile.mask->glyph_id,0,0,0,std::int32_t(ox),std::int32_t(oy)});add_mask(tile.mask);
  }
  if(tiles.empty())return;
  copy.native=p::NativeText{std::make_shared<const text::ShapedRun>(effect->font,copy.text,std::move(tiles),metrics),baseline};
  out.push(std::move(copy),origin,tag);
 };
 if(sh) {
  if(own_color)soften(under,decoration.color);
  soften(ink,sh->shadow.color);
  if(own_color)soften(over,decoration.color);
  return fits;
 }
 const auto own_lines=[&](bool top){if(own_color&&fits)(void)decorate(out,decoration,decoration.color,geometry,dx,dy,origin,tag,top);};
 own_lines(false);
 if(const auto effect=text_effects::gradient(ink,*t->gradient,double(t->gradient->gradient_rect.x)+dx,double(t->gradient->gradient_rect.y)+dy,surface,out.effects)) {
  out.extra_work+=effect->work;
  const auto extent=ink.bounds();
  for(const auto& tile:effect->gradient) {
   const int l=extent.l+tile.x,y=extent.t+tile.y;
   p::Image draw;draw.image=tile.image;draw.opacity=1;
   draw.source={0,0,float(tile.image->width),float(tile.image->height)};
   draw.destination={float(l-dx),float(y-dy),draw.source.width,draw.source.height};
   if(double(draw.destination.x)+dx==l&&double(draw.destination.y)+dy==y){out.push(std::move(draw),origin,tag);continue;}
   // El desplazamiento no se puede restar exacto en float: se anula con
   // traslaciones cuya suma en double es cero, como en los ambitos afines.
   int cancels=0;double tx=dx,ty=dy;
   while((tx!=0||ty!=0)&&cancels<4){const float cx=float(-tx),cy=float(-ty);out.push(p::PushTransform{p::Matrix{1,0,0,1,cx,cy}},origin,tag);tx+=double(cx);ty+=double(cy);++cancels;}
   draw.destination.x=float(l);draw.destination.y=float(y);
   out.push(std::move(draw),origin,tag);
   for(int k=0;k<cancels;++k)out.push(p::PopTransform{},origin,tag);
  }
 }
 own_lines(true);
 return fits;
}
// Sustituye cada Text / TextShadow por sus runs resueltos. Devuelve las mascaras.
std::vector<std::shared_ptr<const text::GlyphMaskA8>> resolve_text(Work& w,TextHost* host,bool trim=true) {
 std::vector<std::shared_ptr<const text::GlyphMaskA8>> masks;
 PointerSet local_seen;
 PointerSet& seen=host?host->frame_masks():local_seen;
 seen.reset();
 Work next;next.report=w.report;next.diagnostic=w.diagnostic;
 next.effects=w.effects;next.width=w.width;next.height=w.height;
 next.reserve(w.commands.size());
 // Los ambitos afines (T4.1) resuelven su texto antes que el cuadro y no
 // cuentan como cuadro nuevo: solo la llamada del cuadro poda las caches.
 if(host&&trim)host->trim_caches();
 Displacement displacement;
 PlaceScratch scratch;std::vector<Placed> placed;
 std::string key;std::vector<std::shared_ptr<const text::GlyphMaskA8>> line_masks;
 const auto tile_mask=[&](const std::shared_ptr<const text::GlyphMaskA8>& m){if(seen.insert(m.get()))masks.push_back(m);};
 for(std::size_t i=0;i<w.commands.size();++i) {
  auto& command=w.commands[i];
  displacement.apply(command);
  const auto* t=std::get_if<p::Text>(&command);
  const auto* sh=std::get_if<p::TextShadow>(&command);
  if(!t&&!sh){next.push(std::move(command),w.origin[i],w.tag[i]);continue;}
  placed.clear();std::int32_t size_26_6=0;bool ok=false;TextHost::LineGeometry geometry{};
  std::span<const std::shared_ptr<const text::GlyphMaskA8>> kept_masks;
  if(host&&!host->empty()) {
   const TextInput input=t?TextInput{&t->text,t->rect,&t->font_family,t->font_size,t->font_weight,t->text_align,w.spacing[i],0,0,t->font_style}
                          :TextInput{&sh->text,sh->rect,&sh->font_family,sh->font_size,sh->font_weight,sh->text_align,w.spacing[i],0,0,sh->font_style};
   // La sombra desplaza el origen dentro del kernel; el destino ya lo incluye.
   TextInput shifted=input;
   if(sh){shifted.extra_x=double(sh->shadow.offset_x);shifted.extra_y=double(sh->shadow.offset_y);}
   // Linea ya colocada en un cuadro anterior con las mismas entradas: se
   // reutilizan sus runs y sus mascaras, que son identicos (T2.3).
   line_key(key,shifted,displacement.x(),displacement.y());
   // Lo que se ve de una letra grande: la superficie y, con desenfoque, tambien
   // la tinta de fuera que llega a ella. Solo cuenta si la linea lleva baldosas.
   const int margin=sh&&sh->shadow.blur_radius>0?text_effects::blur_reach(std::min(double(sh->shadow.blur_radius),double(max_text_blur))/2)+1:0;
   if(margin)key.append(reinterpret_cast<const char*>(&margin),sizeof(margin));
   const auto visible=text_effects::PixelBox{0,0,w.width,w.height}.inflate(margin);
   const auto* kept=host->find_line(key);
   if(kept&&kept->tiled&&(kept->visible.left!=visible.l||kept->visible.top!=visible.t||kept->visible.right!=visible.r||kept->visible.bottom!=visible.b))kept=nullptr;
   if(kept) {
    for(std::size_t r=0;r<kept->runs.size();++r)
     placed.push_back({kept->runs[r].first,kept->runs[r].second,r<kept->colors.size()?kept->colors[r]:TextHost::RunColor{}});
    for(const auto& m:kept->masks)if(seen.insert(m.get()))masks.push_back(m);
    kept_masks=kept->masks;line_masks.clear();
    size_26_6=kept->size_26_6;geometry=kept->geometry;w.report->glyphs+=kept->glyphs;w.report->missing_glyphs+=kept->missing;ok=true;
   } else {
    const auto glyphs_before=w.report->glyphs,missing_before=w.report->missing_glyphs;
    line_masks.clear();bool tiled=false;
    ok=place(*host,shifted,displacement.x(),displacement.y(),size_26_6,geometry,placed,seen,masks,*w.report,scratch,visible,tiled,&line_masks);
    if(ok) {
     TextHost::PlacedLine line;
     line.runs.reserve(placed.size());
     bool any_color=false;
     for(const auto& r:placed){line.runs.emplace_back(r.run,r.baseline);any_color|=r.color.set;}
     if(any_color){line.colors.reserve(placed.size());for(const auto& r:placed)line.colors.push_back(r.color);}
     std::sort(line_masks.begin(),line_masks.end());
     line_masks.erase(std::unique(line_masks.begin(),line_masks.end()),line_masks.end());
     line.masks=line_masks;
     line.size_26_6=size_26_6;line.geometry=geometry;line.glyphs=w.report->glyphs-glyphs_before;line.missing=w.report->missing_glyphs-missing_before;
     line.tiled=tiled;line.visible={visible.l,visible.t,visible.r,visible.b};
     host->keep_line(key,std::move(line));
    }
   }
  }
  if(!ok) {
   // Sin host o sin fuentes: en estricto el kernel rechazara el comando sin nativa.
   if(w.diagnostic)w.dropped(w.origin[i],w.tag[i],Reason::text_not_resolved);
   else next.push(std::move(command),w.origin[i],w.tag[i]);
   continue;
  }
  ++w.report->text_commands;
  // Subrayado y linea superior debajo del texto; tachado encima (CSS Text
  // Decoration 3, orden de pintado). La sombra lleva las mismas lineas en su color.
  const auto& decoration=t?t->decoration:sh->decoration;
  const p::Color line_color=decoration.color.a>0?decoration.color:t?t->color:sh->shadow.color;
  bool decoration_failed=false;
  const auto too_many=[&]{
   if(decoration_failed)return;
   decoration_failed=true;
   // Diagnostico: el texto se pinta y la decoracion que no cabe se omite.
   if(w.diagnostic){++w.report->degraded;w.note(w.origin[i],w.tag[i],Reason::limit,Action::approximated);}
   else if(!w.decoration_limit)w.decoration_limit.emplace(w.origin[i],w.tag[i]);
  };
  // T4.8 y T4.5: con desenfoque o con degradado la linea no se pinta glifo a
  // glifo; su efecto entero, decoraciones incluidas, sale de text_effects.
  if((sh&&sh->shadow.blur_radius>0&&!sh->shadow.inset&&sh->shadow.spread_radius==0&&sh->shadow.blur_radius<=max_text_blur)||(t&&t->gradient)) {
   if(kept_masks.empty())kept_masks=line_masks;
   const auto ink=line_ink(placed,kept_masks,
    (t?double(t->rect.x):double(sh->rect.x))+displacement.x()+(sh?double(sh->shadow.offset_x):0.0),displacement.y()+(sh?double(sh->shadow.offset_y):0.0));
   if(!paint_text_effect(next,command,placed,ink,size_26_6,geometry,displacement.x(),displacement.y(),w.origin[i],w.tag[i],tile_mask))too_many();
   continue;
  }
  if(decoration.lines&&!decorate(next,decoration,line_color,geometry,displacement.x(),displacement.y(),w.origin[i],w.tag[i],false))too_many();
  for(auto& run:placed) {
   if(t){auto copy=*t;copy.font_size=float(size_26_6)/64.f;copy.wrap=AETHER_FALSE;copy.native=p::NativeText{std::move(run.run),run.baseline};
    // Capa de un emoji en color: el color de su paleta, sin mezclar con el del
    // texto (el color CSS solo tine las capas 0xFFFF, como en Chrome y DirectWrite).
    if(run.color.set)copy.color={run.color.r,run.color.g,run.color.b,run.color.a};
    next.push(std::move(copy),w.origin[i],w.tag[i]);}
   else {auto copy=*sh;copy.font_size=float(size_26_6)/64.f;copy.wrap=AETHER_FALSE;copy.native=p::NativeText{std::move(run.run),run.baseline};next.push(std::move(copy),w.origin[i],w.tag[i]);}
  }
  if(decoration.lines&&!decorate(next,decoration,line_color,geometry,displacement.x(),displacement.y(),w.origin[i],w.tag[i],true))too_many();
 }
 w.commands=std::move(next.commands);w.origin=std::move(next.origin);w.tag=std::move(next.tag);w.spacing=std::move(next.spacing);
 w.extra_work+=next.extra_work;
 return masks;
}

// ---- 4. Motivo de un rechazo ----------------------------------------------------
// El kernel y la preparacion devuelven un estado generico. Aqui se traduce a un
// motivo estable mirando el comando que rechazaron. `none` = el comando en si
// no tiene nada que el render no sepa pintar (el motivo sale entonces del estado).
Reason explain(const Command& c) noexcept {
 const auto rounded=[](const p::Radii& r){return min_radius(r)!=0||!uniform(r);};
 if(const auto* t=std::get_if<p::Text>(&c))return t->native?Reason::none:Reason::text_not_resolved;
 if(const auto* t=std::get_if<p::TextShadow>(&c)) {
  const auto& s=t->shadow;
  if(s.inset||s.spread_radius!=0||s.blur_radius!=0)return t->native||s.inset||s.spread_radius!=0||s.blur_radius>max_text_blur?Reason::text_shadow_blur:Reason::text_not_resolved;
  return t->native?Reason::none:Reason::text_not_resolved;
 }
 if(const auto* f=std::get_if<p::Fill>(&c))return uniform(f->radii)?Reason::none:Reason::nonuniform_radii;
 if(const auto* f=std::get_if<p::Stroke>(&c))return uniform(f->radii)?Reason::none:Reason::nonuniform_radii;
 if(const auto* f=std::get_if<p::LinearGradientFill>(&c))return uniform(f->radii)?Reason::none:Reason::nonuniform_radii;
 if(std::holds_alternative<p::BackdropFilter>(c))return Reason::backdrop_filter;
 if(const auto* k=std::get_if<p::PushClip>(&c))return !uniform(k->radii)?Reason::nonuniform_radii:rounded(k->radii)?Reason::rounded_clip:Reason::none;
 if(const auto* m=std::get_if<p::PushTransform>(&c))return translation(m->matrix)?Reason::none:Reason::transform;
 if(const auto* b=std::get_if<p::BoxShadow>(&c)) {
  const auto& s=b->shadow;
  if(s.inset)return Reason::box_shadow_inset;
  if(rounded(b->radii)&&!exact_uneven(b->radii,b->rect,software::capabilities().rounded_shadows))return Reason::box_shadow_rounded;
  if(s.blur_radius>64||(s.blur_radius>0&&s.blur_radius<software::capabilities().shadow_min_blur)||std::abs(s.spread_radius)>8192||std::abs(s.offset_x)>8192||
     std::abs(s.offset_y)>8192||b->rect.width>8192||b->rect.height>8192)return Reason::box_shadow_range;
  return Reason::none;
 }
 if(const auto* g=std::get_if<p::BorderGroup>(&c)) {
  if(rounded(g->outer_radii)||rounded(g->inner_radii))return Reason::border_rounded;
  for(const auto& side:g->sides)if(side.present&&!software::capabilities().admits_border_style(std::uint32_t(side.style)))return Reason::border_style;
  return Reason::none;
 }
 return Reason::none;
}
Reason from_status(software::Status status) noexcept {
 switch(status) {
 case software::Status::limit_exceeded: return Reason::limit;
 case software::Status::numeric_error: return Reason::geometry_range;
 case software::Status::missing_mask: return Reason::text_not_resolved;
 default: return Reason::other;
 }
}
// T4.2: una sombra con radios que el kernel rechaza por el tope de sus tablas
// (shadow_extent: muy poco desenfoque para el tamano de sus esquinas) o por su
// desenfoque se informa como sombra fuera de rango, no como estado generico.
Reason from_result(const software::Result& result) noexcept {
 if(result.status==software::Status::unsupported&&
    (result.refused==resolved::Refusal::shadow_extent||result.refused==resolved::Refusal::shadow_blur))return Reason::box_shadow_range;
 return from_status(result.status);
}
Reason why_rejected(const Work& w,std::size_t i,Reason fallback) noexcept {
 if(i>=w.commands.size())return fallback;
 const auto specific=explain(w.commands[i]);
 return specific==Reason::none?fallback:specific;
}

// ---- 5. Modo diagnostico: degradar el comando que el kernel rechazo -----------
bool degrade(Work& w,std::size_t i,Reason why) {
 if(i>=w.commands.size())return false;
 auto& command=w.commands[i];
 if(auto* clip=std::get_if<p::PushClip>(&command)) {
  if(min_radius(clip->radii)!=0||!uniform(clip->radii)){clip->radii=all(0);w.degraded(i,why);return true;}
  if(far(clip->rect)){clip->rect=near(clip->rect);return true;}
  // Ultimo recurso: un recorte que no se puede expresar se sustituye por uno
  // vacio de efecto (todo el plano), para no perder el resto del frame.
  const p::Rect everything{-far_limit,-far_limit,2*far_limit,2*far_limit};
  if(clip->rect.x==everything.x&&clip->rect.y==everything.y&&clip->rect.width==everything.width&&clip->rect.height==everything.height)return false;
  clip->rect=everything;w.degraded(i,why);return true;
 }
 if(auto* transform=std::get_if<p::PushTransform>(&command)) {
  if(transform->matrix.dx==0&&transform->matrix.dy==0&&translation(transform->matrix))return false;
  transform->matrix=p::identity;w.degraded(i,why);return true;
 }
 if(const auto* border=std::get_if<p::BorderGroup>(&command)) {
  std::vector<Command> fills;as_fills(*border,fills);
  const auto origin=w.origin[i],tag=w.tag[i];
  w.degraded(i,why);w.erase(i);
  for(std::size_t k=0;k<fills.size();++k) {
   w.commands.insert(w.commands.begin()+std::ptrdiff_t(i+k),std::move(fills[k]));
   w.origin.insert(w.origin.begin()+std::ptrdiff_t(i+k),origin);w.tag.insert(w.tag.begin()+std::ptrdiff_t(i+k),tag);
   w.spacing.insert(w.spacing.begin()+std::ptrdiff_t(i+k),0.f);
  }
  return true;
 }
 const bool draw=std::holds_alternative<p::Fill>(command)||std::holds_alternative<p::Stroke>(command)||
  std::holds_alternative<p::Text>(command)||std::holds_alternative<p::TextShadow>(command)||
  std::holds_alternative<p::BoxShadow>(command)||std::holds_alternative<p::LinearGradientFill>(command)||
  std::holds_alternative<p::Image>(command)||std::holds_alternative<p::BackdropFilter>(command);
 if(!draw)return false;
 // Primero la forma barata (sin radios); si aun asi no entra, se omite.
 const auto square=[&](p::Radii& radii){if(min_radius(radii)==0&&uniform(radii))return false;radii=all(0);w.degraded(i,why);return true;};
 if(auto* fill=std::get_if<p::Fill>(&command);fill&&square(fill->radii))return true;
 if(auto* stroke=std::get_if<p::Stroke>(&command);stroke&&square(stroke->radii))return true;
 if(auto* gradient=std::get_if<p::LinearGradientFill>(&command);gradient&&square(gradient->radii))return true;
 w.dropped(w.origin[i],w.tag[i],why);w.erase(i);
 return true;
}

// ---- 3b. Imagenes reducidas por area (T4.6) ---------------------------------------
// El kernel muestrea las imagenes con un bilineal, que al reducir mas de 1,25
// veces pierde detalle y produce aliasing. Aqui, ya en pixeles de dispositivo,
// una imagen que se reduce se sustituye por su promedio por area exacto al
// tamano de destino (filtro de caja con cobertura fraccionaria), y el kernel la
// pinta casi 1:1. Las teselas repetidas comparten la misma version reducida.
struct ReducedKey {
 const p::DecodedImage* image;float x,y,w,h;int tw,th;
 bool operator==(const ReducedKey& o) const noexcept {return image==o.image&&x==o.x&&y==o.y&&w==o.w&&h==o.h&&tw==o.tw&&th==o.th;}
};
std::shared_ptr<const p::DecodedImage> area_reduce(const p::DecodedImage& in,p::Rect source,int tw,int th) {
 auto out=std::make_shared<p::DecodedImage>();
 out->width=tw;out->height=th;out->pixels.resize(std::size_t(tw)*std::size_t(th)*4);
 const double sx=double(source.width)/tw,sy=double(source.height)/th;
 // Pesos por eje: cuanto de cada columna (fila) de la imagen cae en cada texel.
 struct Span { int first{}; std::vector<double> weight; };
 const auto spans=[](double origin,double step,int count,int limit) {
  std::vector<Span> result;result.resize(std::size_t(count));
  for(int k=0;k<count;++k) {
   const double a=origin+k*step,b=a+step;
   Span s;s.first=int(std::floor(a));
   for(int p=s.first;p<int(std::ceil(b));++p)s.weight.push_back((std::min(b,double(p)+1)-std::max(a,double(p)))/step);
   // Fuera de la imagen se repite el borde, como el muestreo del kernel.
   (void)limit;result[std::size_t(k)]=std::move(s);
  }
  return result;
 };
 const auto columns=spans(source.x,sx,tw,in.width),rows=spans(source.y,sy,th,in.height);
 std::vector<double> line(std::size_t(tw)*4);
 for(int v=0;v<th;++v) {
  std::fill(line.begin(),line.end(),0.0);
  const auto& row=rows[std::size_t(v)];
  for(std::size_t j=0;j<row.weight.size();++j) {
   const int y=std::clamp(row.first+int(j),0,in.height-1);const double wy=row.weight[j];
   const auto* src=in.pixels.data()+std::size_t(y)*std::size_t(in.width)*4;
   for(int u=0;u<tw;++u) {
    const auto& col=columns[std::size_t(u)];double acc[4]{};
    for(std::size_t i=0;i<col.weight.size();++i) {
     const int x=std::clamp(col.first+int(i),0,in.width-1);const auto* p=src+std::size_t(x)*4;
     for(int c=0;c<4;++c)acc[c]+=col.weight[i]*p[c];
    }
    for(int c=0;c<4;++c)line[std::size_t(u)*4+std::size_t(c)]+=wy*acc[c];
   }
  }
  auto* dst=out->pixels.data()+std::size_t(v)*std::size_t(tw)*4;
  for(int u=0;u<tw;++u) {
   const long a=std::clamp(std::lround(line[std::size_t(u)*4+3]),0L,255L);
   for(int c=0;c<3;++c)dst[std::size_t(u)*4+std::size_t(c)]=std::uint8_t(std::clamp(std::lround(line[std::size_t(u)*4+std::size_t(c)]),0L,a));
   dst[std::size_t(u)*4+3]=std::uint8_t(a);
  }
 }
 return out;
}
void reduce_images(Work& w) {
 constexpr double threshold=1.25;
 std::vector<std::pair<ReducedKey,std::shared_ptr<const p::DecodedImage>>> made;
 for(auto& command:w.commands) {
  auto* image=std::get_if<p::Image>(&command);
  if(!image||!image->image||image->affine)continue; // T6.10: la capa afin se remuestrea entera
  const double rx=double(image->source.width)/image->destination.width,ry=double(image->source.height)/image->destination.height;
  if(!(rx>threshold||ry>threshold))continue;
  const auto target=[](double dest,double src,double ratio){
   if(!(ratio>threshold))return int(std::ceil(src));
   return int(std::clamp(std::round(dest),1.0,std::ceil(src)));
  };
  const int tw=target(image->destination.width,image->source.width,rx),th=target(image->destination.height,image->source.height,ry);
  if(tw<1||th<1||tw>8192||th>8192)continue;
  const ReducedKey key{image->image.get(),image->source.x,image->source.y,image->source.width,image->source.height,tw,th};
  std::shared_ptr<const p::DecodedImage> reduced;
  for(const auto& [k,v]:made)if(k==key){reduced=v;break;}
  if(!reduced){reduced=area_reduce(*image->image,image->source,tw,th);made.push_back({key,reduced});}
  image->source={0,0,float(tw),float(th)};image->image=std::move(reduced);
 }
}

// ---- 2b. Ambitos afines (T4.1) ---------------------------------------------------
// El kernel solo acepta traslaciones. Un PUSH_TRANSFORM con rotacion, sesgo o
// escala distinta por eje se pinta aqui, sin tocar el kernel: su contenido se
// rasteriza en una capa local (otra pasada del mismo camino general) y la capa
// se remuestrea a pixeles de dispositivo con la matriz completa. El resultado
// vuelve a la lista como imagenes alineadas a pixel, que el kernel compone con
// source-over igual que cualquier otra imagen, dentro de los recortes, grupos
// de opacidad y orden de la lista original.
//  - Camino exacto: si la parte lineal es una escala uniforme por una permutacion
//    con signos (giros de 90, 180 y 270 grados, espejos), la capa se dibuja a la
//    misma escala, alineada para que cada centro de pixel de dispositivo caiga en
//    un centro de texel, y se copia texel a texel. Una figura girada 90 grados es
//    byte a byte la figura dibujada ya girada.
//  - Camino general: la capa se dibuja a dos veces el mayor valor singular de la
//    matriz y cada pixel promedia g x g muestras bilineales de su huella.
struct Affine { double a{1},b{},c{},d{1},e{},f{}; }; // x' = a x + c y + e; y' = b x + d y + f
Affine affine(const p::Matrix& m) noexcept {return {m.m11,m.m12,m.m21,m.m22,m.dx,m.dy};}
Affine then(const Affine& outer,const Affine& in) noexcept { // outer(in(p))
 return {outer.a*in.a+outer.c*in.b,outer.b*in.a+outer.d*in.b,outer.a*in.c+outer.c*in.d,outer.b*in.c+outer.d*in.d,
         outer.a*in.e+outer.c*in.f+outer.e,outer.b*in.e+outer.d*in.f+outer.f};
}
double determinant(const Affine& m) noexcept {return m.a*m.d-m.b*m.c;}
Affine inverse(const Affine& m) noexcept {
 const double det=determinant(m);
 Affine r{m.d/det,-m.b/det,-m.c/det,m.a/det,0,0};
 r.e=-(r.a*m.e+r.c*m.f);r.f=-(r.b*m.e+r.d*m.f);
 return r;
}
bool finite(const Affine& m) noexcept {
 return std::isfinite(m.a)&&std::isfinite(m.b)&&std::isfinite(m.c)&&std::isfinite(m.d)&&std::isfinite(m.e)&&std::isfinite(m.f);
}
struct Box {
 double l{std::numeric_limits<double>::infinity()},t{l},r{-l},b{-l};
 bool empty() const noexcept {return !(l<r&&t<b);}
 void add(double x,double y) noexcept {l=std::min(l,x);t=std::min(t,y);r=std::max(r,x);b=std::max(b,y);}
 void add(const Box& o) noexcept {if(!o.empty()){add(o.l,o.t);add(o.r,o.b);}}
 Box intersect(const Box& o) const noexcept {return {std::max(l,o.l),std::max(t,o.t),std::min(r,o.r),std::min(b,o.b)};}
 Box inflate(double dx,double dy) const noexcept {return {l-dx,t-dy,r+dx,b+dy};}
};
Box box(p::Rect r) noexcept {Box out;out.add(r.x,r.y);out.add(double(r.x)+r.width,double(r.y)+r.height);return out;}
Box mapped(const Affine& m,const Box& in) noexcept {
 Box out;if(in.empty())return out;
 for(const double x:{in.l,in.r})for(const double y:{in.t,in.b})out.add(m.a*x+m.c*y+m.e,m.b*x+m.d*y+m.f);
 return out;
}
// Cota de lo que pinta un texto: el rectangulo no acota los glifos (sin ajuste
// la linea se sale de el). Se supone como mucho un em de avance por punto de
// codigo, desbordando a cualquier lado, y un em de margen vertical.
Box text_bounds(const std::string& text,p::Rect rect,float font_size,aether_bool_t wrap,float spacing) noexcept {
 std::size_t points=0,breaks=0;
 for(const unsigned char ch:text){if((ch&0xC0)!=0x80)++points;if(ch=='\n')++breaks;}
 const double em=std::max(0.0,double(font_size)),advance=double(points)*(em+std::abs(double(spacing)));
 double width=std::max(double(rect.width),0.0),lines=double(breaks+1);
 if(wrap&&width>0)lines+=std::ceil(advance/std::max(width,em));
 const double over=std::max(0.0,advance-width);
 Box out=box(rect);
 out.l-=over+em;out.r+=over+em;out.t-=em;out.b=std::max(out.b,double(rect.y)+lines*1.5*em)+em;
 return out;
}
Box draw_bounds(const Command& c,float spacing) noexcept {
 if(const auto* f=std::get_if<p::Fill>(&c))return box(f->rect);
 if(const auto* s=std::get_if<p::Stroke>(&c))return box(s->rect).inflate(s->stroke_width,s->stroke_width);
 if(const auto* g=std::get_if<p::LinearGradientFill>(&c))return box(g->rect);
 if(const auto* b=std::get_if<p::BorderGroup>(&c))return box(b->outer);
 if(const auto* i=std::get_if<p::Image>(&c))return box(i->destination);
 if(const auto* f=std::get_if<p::BackdropFilter>(&c))return box(f->rect);
 if(const auto* s=std::get_if<p::BoxShadow>(&c)) {
  const auto& sh=s->shadow;
  if(sh.inset)return box(s->rect);
  const double grow=std::abs(double(sh.spread_radius))+2*std::abs(double(sh.blur_radius))+2;
  Box out=box(s->rect);out.l+=sh.offset_x;out.r+=sh.offset_x;out.t+=sh.offset_y;out.b+=sh.offset_y;
  return out.inflate(grow,grow);
 }
 if(const auto* t=std::get_if<p::Text>(&c))return text_bounds(t->text,t->rect,t->font_size,t->wrap,spacing);
 if(const auto* t=std::get_if<p::TextShadow>(&c)) {
  const auto& sh=t->shadow;
  Box out=text_bounds(t->text,t->rect,t->font_size,t->wrap,spacing);
  out.l+=sh.offset_x;out.r+=sh.offset_x;out.t+=sh.offset_y;out.b+=sh.offset_y;
  const double grow=std::abs(double(sh.spread_radius))+2*std::abs(double(sh.blur_radius))+2;
  return out.inflate(grow,grow);
 }
 return {};
}
// Fin del ambito que abre el PUSH_TRANSFORM i, con todos los ambitos de dentro
// cerrados. Sin el, el ambito se deja al kernel, que lo rechaza como antes.
std::optional<std::size_t> scope_end(const Work& w,std::size_t i) noexcept {
 int transforms=0,clips=0,layers=0,scrolls=0,chunks=0;
 for(std::size_t k=i;k<w.commands.size();++k) {
  const auto& c=w.commands[k];
  if(std::holds_alternative<p::PushTransform>(c))++transforms;
  else if(std::holds_alternative<p::PopTransform>(c)){if(--transforms==0)return clips||layers||scrolls||chunks?std::nullopt:std::optional{k};}
  else if(std::holds_alternative<p::PushClip>(c))++clips;
  else if(std::holds_alternative<p::PopClip>(c)){if(--clips<0)return std::nullopt;}
  else if(std::holds_alternative<p::BeginOpacity>(c))++layers;
  else if(std::holds_alternative<p::EndOpacity>(c)){if(--layers<0)return std::nullopt;}
  else if(std::holds_alternative<p::PushScroll>(c))++scrolls;
  else if(std::holds_alternative<p::PopScroll>(c)){if(--scrolls<0)return std::nullopt;}
  else if(std::holds_alternative<p::BeginChunk>(c))++chunks;
  else if(std::holds_alternative<p::EndChunk>(c)){if(--chunks<0)return std::nullopt;}
 }
 return std::nullopt;
}
// Caja local (coordenadas del ambito) de lo que pinta el contenido [from,to).
Box content_bounds(const Work& w,std::size_t from,std::size_t to) noexcept {
 std::vector<Affine> matrices{Affine{}};std::vector<Box> clips;Box out;
 for(std::size_t k=from;k<to;++k) {
  const auto& c=w.commands[k];
  if(const auto* push=std::get_if<p::PushTransform>(&c)){matrices.push_back(then(matrices.back(),affine(push->matrix)));continue;}
  if(std::holds_alternative<p::PopTransform>(c)){if(matrices.size()>1)matrices.pop_back();continue;}
  if(const auto* clip=std::get_if<p::PushClip>(&c)) {
   Box mapped_clip=mapped(matrices.back(),box(clip->rect));
   if(!clips.empty())mapped_clip=mapped_clip.intersect(clips.back());
   clips.push_back(mapped_clip);continue;
  }
  if(std::holds_alternative<p::PopClip>(c)){if(!clips.empty())clips.pop_back();continue;}
  Box drawn=mapped(matrices.back(),draw_bounds(c,w.spacing[k]));
  if(!clips.empty())drawn=drawn.intersect(clips.back());
  out.add(drawn);
 }
 return out;
}
void copy_range(Work& to,const Work& from,std::size_t begin,std::size_t end) {
 to.reserve(end-begin);
 for(std::size_t k=begin;k<end;++k)to.push(from.commands[k],from.origin[k],from.tag[k],from.spacing[k]);
}
void replace_range(Work& w,std::size_t begin,std::size_t end,Work&& with) {
 const auto b=std::ptrdiff_t(begin),e=std::ptrdiff_t(end);
 w.commands.erase(w.commands.begin()+b,w.commands.begin()+e);w.origin.erase(w.origin.begin()+b,w.origin.begin()+e);
 w.tag.erase(w.tag.begin()+b,w.tag.begin()+e);w.spacing.erase(w.spacing.begin()+b,w.spacing.begin()+e);
 w.commands.insert(w.commands.begin()+b,std::make_move_iterator(with.commands.begin()),std::make_move_iterator(with.commands.end()));
 w.origin.insert(w.origin.begin()+b,with.origin.begin(),with.origin.end());
 w.tag.insert(w.tag.begin()+b,with.tag.begin(),with.tag.end());
 w.spacing.insert(w.spacing.begin()+b,with.spacing.begin(),with.spacing.end());
}
// Una parte lineal "casi" exacta (el motor entrega seno y coseno en float: un
// giro de 90 grados llega con cos = -4e-8) se ajusta al eje, como los degradados.
bool snap_exact(Affine& m,double& scale) noexcept {
 constexpr double epsilon=1e-6;
 const double big=std::max({std::abs(m.a),std::abs(m.b),std::abs(m.c),std::abs(m.d)});
 if(!(big>0))return false;
 const auto zero=[&](double v){return std::abs(v)<=epsilon*big;};
 const auto unit=[&](double v){return std::abs(std::abs(v)-big)<=epsilon*big;};
 if(zero(m.b)&&zero(m.c)&&unit(m.a)&&unit(m.d)){m.b=m.c=0;m.a=std::copysign(big,m.a);m.d=std::copysign(big,m.d);scale=big;return true;}
 if(zero(m.a)&&zero(m.d)&&unit(m.b)&&unit(m.c)){m.a=m.d=0;m.b=std::copysign(big,m.b);m.c=std::copysign(big,m.c);scale=big;return true;}
 return false;
}
// Presupuesto de una capa local: 4 Mpx (16 MiB), para que la pasada de dentro
// quepa en el limite de memoria del kernel aun con un grupo de opacidad y texto.
constexpr double layer_budget=4.0*1024*1024;
constexpr int image_tile=2048; // DecodedImage: como mucho 16 MiB por imagen
constexpr int max_affine_depth=8;

// Un ambito afin anidado en el nivel superior de otro (sin recortes, opacidades,
// desplazamientos ni trozos abiertos entre ambos) se saca fuera con la matriz
// compuesta: Push(M1) A Push(M2) X Pop B Pop pasa a
// Push(M1) A Pop Push(M1*M2) X Pop Push(M1) B Pop. Asi X se remuestrea una vez
// y no dos (capa dentro de capa). Las traslaciones abiertas entre ambos entran
// en la matriz compuesta y se reabren para B.
bool hoist_nested(Work& w,std::size_t i,std::size_t end) {
 int clips=0,layers=0,scrolls=0,chunks=0;
 std::vector<std::size_t> open; // traslaciones abiertas (indices) al nivel del ambito i
 for(std::size_t k=i+1;k<end;++k) {
  const auto& c=w.commands[k];
  if(std::holds_alternative<p::PushClip>(c))++clips;
  else if(std::holds_alternative<p::PopClip>(c))--clips;
  else if(std::holds_alternative<p::BeginOpacity>(c))++layers;
  else if(std::holds_alternative<p::EndOpacity>(c))--layers;
  else if(std::holds_alternative<p::PushScroll>(c))++scrolls;
  else if(std::holds_alternative<p::PopScroll>(c))--scrolls;
  else if(std::holds_alternative<p::BeginChunk>(c))++chunks;
  else if(std::holds_alternative<p::EndChunk>(c))--chunks;
  else if(std::holds_alternative<p::PopTransform>(c)){if(!open.empty())open.pop_back();}
  else if(const auto* push=std::get_if<p::PushTransform>(&c)) {
   if(translation(push->matrix)){open.push_back(k);continue;}
   if(clips||layers||scrolls||chunks)return false;
   const auto inner_end=scope_end(w,k);
   if(!inner_end||*inner_end>=end)return false;
   Affine combined=affine(std::get<p::PushTransform>(w.commands[i]).matrix);
   for(const auto t:open)combined=then(combined,affine(std::get<p::PushTransform>(w.commands[t]).matrix));
   combined=then(combined,affine(push->matrix));
   const auto origin=w.origin[i],tag=w.tag[i];
   Work out;
   copy_range(out,w,i,k);                                     // Push(M1) A con sus traslaciones
   for(std::size_t n=0;n<open.size();++n)out.push(p::PopTransform{},origin,tag);
   out.push(p::PopTransform{},origin,tag);                    // fin de M1
   out.push(p::PushTransform{p::Matrix{float(combined.a),float(combined.b),float(combined.c),float(combined.d),float(combined.e),float(combined.f)}},w.origin[k],w.tag[k]);
   copy_range(out,w,k+1,*inner_end+1);                        // X y su Pop
   copy_range(out,w,i,i+1);                                   // Push(M1)
   for(const auto t:open)copy_range(out,w,t,t+1);             // traslaciones reabiertas
   copy_range(out,w,*inner_end+1,end+1);                      // B y el Pop de M1
   replace_range(w,i,end+1,std::move(out));
   return true;
  }
 }
 return false;
}
// Ambitos afines ya remuestreados (T4.1). Un elemento girado que no cambia
// mientras otra parte de la pagina si lo hace se pintaria igual: la clave lleva
// todo lo que decide el resultado (comandos del ambito con sus indices, matriz
// de dispositivo, traslaciones exteriores, recorte, tamano de la superficie,
// banderas, host de texto con su generacion y registro de imagenes), en bits.
// Se reutiliza la misma sustitucion (mismas imagenes, por puntero), asi que el
// nucleo tambien ve que no cambio. Solo se guarda lo que no anoto incidencias.
// Las entradas que no se usaron en el cuadro anterior se retiran.
struct AffineCache {
 // sources: las imagenes de origen del ambito. La clave las identifica por
 // direccion; la entrada las retiene para que esa direccion no se reutilice
 // con otros pixeles mientras la entrada exista.
 struct Entry { std::vector<unsigned char> key; Work replacement; std::vector<std::shared_ptr<const p::DecodedImage>> sources; std::uint64_t extra{},used{},bytes{}; };
 static constexpr std::uint64_t byte_budget=64u<<20;
 std::vector<Entry> entries;std::uint64_t frame{},bytes{},hits{},stores{};
 void begin_frame() {
  ++frame;
  std::erase_if(entries,[&](const Entry& e){if(e.used+1<frame){bytes-=e.bytes;return true;}return false;});
 }
 Entry* find(const std::vector<unsigned char>& key) {
  for(auto& e:entries)if(e.key==key){e.used=frame;++hits;return &e;}
  return nullptr;
 }
 void store(std::vector<unsigned char>&& key,const Work& replacement,std::vector<std::shared_ptr<const p::DecodedImage>>&& sources,std::uint64_t extra) {
  std::uint64_t size=key.size();
  for(const auto& c:replacement.commands)if(const auto* image=std::get_if<p::Image>(&c))if(image->image)size+=image->image->pixels.size();
  if(size>byte_budget)return;
  while(!entries.empty()&&bytes+size>byte_budget){bytes-=entries.front().bytes;entries.erase(entries.begin());}
  Entry e;e.key=std::move(key);e.sources=std::move(sources);e.extra=extra;e.used=frame;e.bytes=size;
  copy_range(e.replacement,replacement,0,replacement.commands.size());
  entries.push_back(std::move(e));bytes+=size;++stores;
 }
};
void write_scope_key(std::vector<unsigned char>& out,const Work& w,std::size_t from,std::size_t to);
template<class T> void key_pod(std::vector<unsigned char>& out,const T& v) {
 static_assert(std::is_trivially_copyable_v<T>);const auto at=out.size();out.resize(at+sizeof v);std::memcpy(out.data()+at,&v,sizeof v);
}
std::optional<Outcome> paint_affine(Work& w,TextHost* host,std::uint32_t flags,int depth,int width,int height);

// Rasteriza el contenido de w en [from,to) como capa local de W x H con la
// similaridad (S, -S*o): devuelve los pixeles o un fallo del cuadro.
struct Layer { std::vector<std::uint8_t> pixels; int width{},height{}; };
std::variant<Layer,Outcome,std::monostate> render_layer(Work& w,std::size_t from,std::size_t to,TextHost* host,std::uint32_t flags,int depth,
 double scale,double ox,double oy,int W,int H) {
 Work sub;sub.report=w.report;sub.diagnostic=w.diagnostic;sub.images=w.images;
 sub.effects=w.effects;sub.width=W;sub.height=H;
 copy_range(sub,w,from,to);
 flatten(sub,Similarity{scale,-scale*ox,-scale*oy,true});
 if(auto failed=paint_affine(sub,host,flags,depth+1,W,H))return *failed;
 normalize(sub);
 reduce_images(sub);
 auto masks=resolve_text(sub,host,false);
 if(sub.decoration_limit&&!w.decoration_limit)w.decoration_limit=sub.decoration_limit;
 FrameStore store;
 if(store.resize(Viewport{W,H,1})!=FrameStatus::ok)return Outcome{std::nullopt,software::Result{software::Status::allocation_failed}};
 constexpr std::uint32_t max_retries=256;
 for(;;) {
  p::Snapshot snapshot;snapshot.commands=sub.commands;snapshot.native_text_required=false;
  auto prepared=p::prepare(snapshot);
  if(auto* error=std::get_if<p::Error>(&prepared)) {
   const bool located=error->index&&*error->index<sub.origin.size();
   const auto why=located?why_rejected(sub,*error->index,from_code(error->code)):from_code(error->code);
   const bool fixable=error->code==ErrorCode::INVALID_PAYLOAD||error->code==ErrorCode::NUMERIC_RANGE||error->code==ErrorCode::UNSUPPORTED_TAG;
   if(sub.diagnostic&&fixable&&error->index&&w.report->retries<max_retries&&degrade(sub,*error->index,why)){++w.report->retries;continue;}
   if(sub.diagnostic)return std::monostate{};
   if(located)sub.rejected(sub.origin[*error->index],sub.tag[*error->index],why);
   // El indice del error es de la lista de la capa: se traduce al publico.
   p::Error translated=*error;
   if(located)translated.index=std::size_t(sub.origin[*error->index]);else translated.index.reset();
   return Outcome{translated};
  }
  const auto result=software::render_general(store,std::get<p::PreparedFrame>(prepared),masks,nullptr,(flags&reference_flag)!=0);
  if(result.status==software::Status::ok) {
   w.extra_work+=result.pixel_budget+sub.extra_work;
   std::span<const std::uint8_t> pixels;Viewport viewport;std::uint64_t sequence{};
   if(store.confirmed_view(pixels,viewport,sequence)!=FrameStatus::ok||viewport.width!=W||viewport.height!=H)
    return Outcome{std::nullopt,software::Result{software::Status::frame_failed}};
   return Layer{std::vector<std::uint8_t>(pixels.begin(),pixels.end()),W,H};
  }
  const auto index=result.command_index;
  const auto why=why_rejected(sub,index,from_result(result));
  const bool fixable=result.status==software::Status::unsupported||result.status==software::Status::numeric_error||
                     result.status==software::Status::missing_mask||result.status==software::Status::limit_exceeded;
  if(sub.diagnostic&&fixable&&w.report->retries<max_retries&&degrade(sub,index,why)){++w.report->retries;continue;}
  if(sub.diagnostic)return std::monostate{};
  if(index<sub.origin.size())sub.rejected(sub.origin[index],sub.tag[index],why);
  auto failed=result;
  failed.command_index=index<sub.origin.size()?std::size_t(sub.origin[index]):index;
  return Outcome{std::nullopt,failed};
 }
}

// Remuestrea la capa a los pixeles de dispositivo de R (l,t,w,h) con la
// inversa de la matriz y la deja en la lista como imagenes alineadas a pixel.
struct Resample {
 const Layer& layer;Affine inverse;double scale,ox,oy;bool exact;int gx{1},gy{1};
 void texel(double qx,double qy,double out[4]) const noexcept {
  // Bilineal con cero fuera de la capa (centros de texel en k+0.5).
  const double fx=qx-0.5,fy=qy-0.5;
  const double x0=std::floor(fx),y0=std::floor(fy),t=fx-x0,s=fy-y0;
  const int i0=int(x0),j0=int(y0);
  for(int dj=0;dj<2;++dj)for(int di=0;di<2;++di) {
   const int i=i0+di,j=j0+dj;
   if(i<0||j<0||i>=layer.width||j>=layer.height)continue;
   const double weight=(di?t:1-t)*(dj?s:1-s);
   const auto* p=layer.pixels.data()+(std::size_t(j)*std::size_t(layer.width)+std::size_t(i))*4;
   for(int c=0;c<4;++c)out[c]+=weight*p[c];
  }
 }
 void pixel(int X,int Y,std::uint8_t* out) const noexcept {
  const auto local=[&](double px,double py,double& qx,double& qy) {
   const double lx=inverse.a*px+inverse.c*py+inverse.e,ly=inverse.b*px+inverse.d*py+inverse.f;
   qx=scale*(lx-ox);qy=scale*(ly-oy);
  };
  if(exact) {
   double qx,qy;local(X+0.5,Y+0.5,qx,qy);
   const auto i=std::int64_t(std::floor(qx)),j=std::int64_t(std::floor(qy));
   if(i<0||j<0||i>=layer.width||j>=layer.height){std::memset(out,0,4);return;}
   std::memcpy(out,layer.pixels.data()+(std::size_t(j)*std::size_t(layer.width)+std::size_t(i))*4,4);
   return;
  }
  double sum[4]{};
  for(int sy=0;sy<gy;++sy)for(int sx=0;sx<gx;++sx) {
   double qx,qy;local(X+(sx+0.5)/gx,Y+(sy+0.5)/gy,qx,qy);
   texel(qx,qy,sum);
  }
  const double n=double(gx)*gy;
  const auto a=std::uint8_t(std::clamp(std::lround(sum[3]/n),0L,255L));
  for(int c=0;c<3;++c)out[c]=std::uint8_t(std::clamp(std::lround(sum[c]/n),0L,long(a)));
  out[3]=a;
 }
 // Una fila de n pixeles desde (X0,Y). El caso general avanza el punto de forma
 // incremental, salta lo que cae fuera de la capa y usa float: la funcion
 // pixel() es la definicion, esta su version rapida (mismo filtro).
 void row(int X0,int Y,int n,std::uint8_t* out) const noexcept {
  if(exact){for(int x=0;x<n;++x)pixel(X0+x,Y,out+std::size_t(x)*4);return;}
  std::memset(out,0,std::size_t(n)*4);
  // q(X) = base + X*step, centro del pixel.
  const double sx=scale*inverse.a,sy=scale*inverse.b; // dq/dX
  const double ux=scale*inverse.c,uy=scale*inverse.d; // dq/dY
  const double py=Y+0.5;
  const double bx=scale*(inverse.c*py+inverse.e-ox)+scale*inverse.a*0.5;
  const double by=scale*(inverse.d*py+inverse.f-oy)+scale*inverse.b*0.5;
  // Margen: lo que se alejan las submuestras del centro, mas el soporte bilineal.
  const double mx=0.5*(std::abs(sx)+std::abs(ux))+1.5,my=0.5*(std::abs(sy)+std::abs(uy))+1.5;
  double lo=double(X0),hi=double(X0+n);
  const auto clip=[&](double base,double step,double low,double high) {
   // base + X*step en [low,high]
   if(step==0){if(base<low||base>high){lo=1;hi=0;}return;}
   double a=(low-base)/step,b=(high-base)/step;if(a>b)std::swap(a,b);
   lo=std::max(lo,std::floor(a));hi=std::min(hi,std::ceil(b)+1);
  };
  clip(bx,sx,-mx,double(layer.width)+mx);clip(by,sy,-my,double(layer.height)+my);
  if(!(hi>lo))return;
  const int xa=int(lo),xb=int(hi);
  // Desplazamientos de las submuestras respecto del centro, en texeles.
  float offx[256],offy[256];int count=0;
  for(int j=0;j<gy;++j)for(int i=0;i<gx;++i) {
   const double dx=(i+0.5)/gx-0.5,dy=(j+0.5)/gy-0.5;
   offx[count]=float(sx*dx+ux*dy-0.5);offy[count]=float(sy*dx+uy*dy-0.5);++count;
  }
  const int W=layer.width,H=layer.height;const auto* pixels=layer.pixels.data();
  const float inv_n=1.0f/float(count);
  for(int X=xa;X<xb;++X) {
   const double cx=bx+double(X)*sx,cy=by+double(X)*sy;
   float acc[4]{};
   for(int k=0;k<count;++k) {
    const float fx=float(cx)+offx[k],fy=float(cy)+offy[k];
    // floor sin llamar a la biblioteca (sin SSE4.1 std::floor no se expande).
    int i0=int(fx),j0=int(fy);i0-=float(i0)>fx;j0-=float(j0)>fy;
    const float t=fx-float(i0),u=fy-float(j0);
    if(i0>=0&&j0>=0&&i0+1<W&&j0+1<H) {
     const auto* p0=pixels+(std::size_t(j0)*std::size_t(W)+std::size_t(i0))*4;const auto* p1=p0+std::size_t(W)*4;
     const float w00=(1-t)*(1-u),w10=t*(1-u),w01=(1-t)*u,w11=t*u;
     for(int c=0;c<4;++c)acc[c]+=w00*p0[c]+w10*p0[4+c]+w01*p1[c]+w11*p1[4+c];
     continue;
    }
    for(int dj=0;dj<2;++dj)for(int di=0;di<2;++di) {
     const int i=i0+di,j=j0+dj;
     if(i<0||j<0||i>=W||j>=H)continue;
     const float weight=(di?t:1-t)*(dj?u:1-u);
     const auto* p=pixels+(std::size_t(j)*std::size_t(W)+std::size_t(i))*4;
     for(int c=0;c<4;++c)acc[c]+=weight*p[c];
    }
   }
   auto* o=out+std::size_t(X-X0)*4;
   const int a=std::clamp(int(acc[3]*inv_n+0.5f),0,255);
   for(int c=0;c<3;++c)o[c]=std::uint8_t(std::clamp(int(acc[c]*inv_n+0.5f),0,a));
   o[3]=std::uint8_t(a);
  }
 }
};

// Pinta los ambitos afines de w (en coordenadas de dispositivo salvo las
// traslaciones que aun lleva) sobre una superficie de width x height.
std::optional<Outcome> paint_affine(Work& w,TextHost* host,std::uint32_t flags,int depth,int width,int height) {
 struct Saved { double x,y; };
 std::vector<Saved> translations;double acc_x=0,acc_y=0;
 std::vector<Box> clips{Box{0,0,double(width),double(height)}};
 for(std::size_t i=0;i<w.commands.size();++i) {
  auto& command=w.commands[i];
  if(const auto* clip=std::get_if<p::PushClip>(&command)) {
   Box c=box(clip->rect);c.l+=acc_x;c.r+=acc_x;c.t+=acc_y;c.b+=acc_y;
   clips.push_back(c.intersect(clips.back()));continue;
  }
  if(std::holds_alternative<p::PopClip>(command)){if(clips.size()>1)clips.pop_back();continue;}
  if(std::holds_alternative<p::PopTransform>(command)){if(!translations.empty()){acc_x=translations.back().x;acc_y=translations.back().y;translations.pop_back();}continue;}
  const auto* push=std::get_if<p::PushTransform>(&command);
  if(!push)continue;
  if(translation(push->matrix)) {
   translations.push_back({acc_x,acc_y});acc_x+=double(push->matrix.dx);acc_y+=double(push->matrix.dy);continue;
  }
  const auto end=scope_end(w,i);
  if(!end)continue; // ambito mal cerrado: el kernel lo rechaza como antes
  const auto origin=w.origin[i],tag=w.tag[i];
  // Dentro de una capa, mas anidamiento del que se admite: se rechaza igual que antes.
  if(depth>=max_affine_depth) {
   if(!w.diagnostic){w.rejected(origin,tag,Reason::transform);return Outcome{p::Error{ErrorCode::LIMIT_EXCEEDED,std::size_t(origin),int(tag)}};}
   w.dropped(origin,tag,Reason::transform);replace_range(w,i,*end+1,Work{});--i;continue;
  }
  // T4.9: el fondo de un filtro dentro de un ambito afin es la superficie, que la
  // capa local no ve. Todavia no se pinta: se rechaza, o se omite en diagnostico.
  {
   bool dropped=false;
   for(std::size_t k=i+1;k<*end;++k)if(std::holds_alternative<p::BackdropFilter>(w.commands[k])) {
    if(!w.diagnostic){w.rejected(w.origin[k],w.tag[k],Reason::backdrop_filter);return Outcome{p::Error{ErrorCode::UNSUPPORTED_TAG,std::size_t(w.origin[k]),int(w.tag[k])}};}
    w.dropped(w.origin[k],w.tag[k],Reason::backdrop_filter);w.erase(k);dropped=true;break;
   }
   if(dropped){--i;continue;}
  }
  if(hoist_nested(w,i,*end)){--i;continue;}
  Affine device=affine(push->matrix);device.e+=acc_x;device.f+=acc_y;
  double exact_scale=0;
  const bool exact=snap_exact(device,exact_scale);
  const double det=determinant(device);
  const Box local=content_bounds(w,i+1,*end);
  Work replacement;
  // scale(0) y matrices degeneradas no pintan nada, como en CSS.
  if(!finite(device)||!(std::abs(det)>1e-12)||local.empty()){replace_range(w,i,*end+1,std::move(replacement));--i;continue;}
  Box shown=mapped(device,local).inflate(1,1).intersect(clips.back());
  shown={std::floor(shown.l),std::floor(shown.t),std::ceil(shown.r),std::ceil(shown.b)};
  if(shown.empty()){replace_range(w,i,*end+1,std::move(replacement));--i;continue;}
  std::vector<unsigned char> cache_key;
  if(w.affine_cache&&depth==0) {
   write_scope_key(cache_key,w,i,*end+1);
   key_pod(cache_key,device);key_pod(cache_key,acc_x);key_pod(cache_key,acc_y);key_pod(cache_key,clips.back());
   key_pod(cache_key,width);key_pod(cache_key,height);key_pod(cache_key,flags);key_pod(cache_key,w.diagnostic);
   key_pod(cache_key,reinterpret_cast<std::uintptr_t>(host));key_pod(cache_key,host?host->generation():std::uint64_t(0));
   key_pod(cache_key,w.sink_affine);
   if(auto* hit=w.affine_cache->find(cache_key)) {
    copy_range(replacement,hit->replacement,0,hit->replacement.commands.size());
    for(const auto& c:replacement.commands)if(const auto* im=std::get_if<p::Image>(&c))if(im->affine)w.used_sink_affine=true;
    w.extra_work+=hit->extra;
    const auto inserted=replacement.commands.size();
    replace_range(w,i,*end+1,std::move(replacement));
    i+=inserted;--i;continue;
   }
  }
  const std::uint32_t issues_before=w.report?w.report->issue_count:0;
  const std::uint64_t work_before=w.extra_work;
  const Affine inv=inverse(device);
  const Box needed=mapped(inv,shown).intersect(local);
  if(needed.empty()){replace_range(w,i,*end+1,std::move(replacement));--i;continue;}
  // Valores singulares: escala de la capa y huella de un pixel de dispositivo.
  const double T=device.a*device.a+device.b*device.b+device.c*device.c+device.d*device.d;
  const double sigma=std::sqrt(std::max(0.0,(T+std::sqrt(std::max(0.0,T*T-4*det*det)))/2));
  bool use_exact=exact;
  double scale=exact?exact_scale:2*sigma;
  double ox=0,oy=0;int W=0,H=0;
  for(int attempt=0;attempt<64;++attempt) {
   if(use_exact) {
    ox=needed.l-1/scale;oy=needed.t-1/scale;
    // Alinea los centros de pixel de dispositivo con centros de texel.
    const double px=shown.l+0.5,py=shown.t+0.5;
    const double qx=scale*(inv.a*px+inv.c*py+inv.e-ox),qy=scale*(inv.b*px+inv.d*py+inv.f-oy);
    ox+=(qx-std::floor(qx)-0.5)/scale;oy+=(qy-std::floor(qy)-0.5)/scale;
    W=int(std::ceil(scale*(needed.r-ox)))+1;H=int(std::ceil(scale*(needed.b-oy)))+1;
   } else {
    ox=needed.l-1/scale;oy=needed.t-1/scale;
    W=int(std::ceil(scale*(needed.r-needed.l)))+2;H=int(std::ceil(scale*(needed.b-needed.t)))+2;
   }
   if(W>0&&H>0&&W<=8192&&H<=8192&&double(W)*H<=layer_budget)break;
   // Capa demasiado grande: se baja su resolucion (pierde el camino exacto).
   use_exact=false;
   scale*=std::sqrt(layer_budget/std::max(1.0,double(std::max(W,1))*std::max(H,1)))*0.98;
   scale=std::min(scale,8192.0/std::max(1.0,needed.r-needed.l+2/scale));
   scale=std::min(scale,8192.0/std::max(1.0,needed.b-needed.t+2/scale));
   W=H=0;
  }
  if(!(W>0&&H>0)) {
   if(!w.diagnostic){w.rejected(origin,tag,Reason::limit);return Outcome{p::Error{ErrorCode::LIMIT_EXCEEDED,std::size_t(origin),int(tag)}};}
   w.dropped(origin,tag,Reason::limit);replace_range(w,i,*end+1,std::move(replacement));--i;continue;
  }
  auto rendered=render_layer(w,i+1,*end,host,flags,depth,scale,ox,oy,W,H);
  if(auto* failed=std::get_if<Outcome>(&rendered))return *failed;
  if(std::holds_alternative<std::monostate>(rendered)) {
   w.dropped(origin,tag,Reason::transform);replace_range(w,i,*end+1,std::move(replacement));--i;continue;
  }
  const auto& layer=std::get<Layer>(rendered);
  Resample sampler{layer,inv,scale,ox,oy,use_exact};
  if(!use_exact) {
   // Una submuestra por texel de la capa en cada eje (redondeado: la escala de la
   // capa lleva un poco de margen y pasar de 2 a 3 costaria 2,25 veces mas).
   sampler.gx=int(std::clamp(std::round(scale*std::hypot(inv.a,inv.b)),2.0,16.0));
   sampler.gy=int(std::clamp(std::round(scale*std::hypot(inv.c,inv.d)),2.0,16.0));
  }
  // Las traslaciones exteriores se anulan con empujes cuya suma en double (la
  // que lleva el kernel) es cero exacto, para que la imagen caiga en enteros.
  int cancels=0;
  {
   double tx=acc_x,ty=acc_y;
   while((tx!=0||ty!=0)&&cancels<4) {
    const float cx=float(-tx),cy=float(-ty);
    replacement.push(p::PushTransform{p::Matrix{1,0,0,1,cx,cy}},origin,tag);
    tx+=double(cx);ty+=double(cy);++cancels;
   }
  }
  const int L=int(shown.l),Tt=int(shown.t),Wd=int(shown.r-shown.l),Hd=int(shown.b-shown.t);
  bool painted=false;
  // T6.10: el receptor remuestrea la capa (la misma cuenta que Resample::row y,
  // con exact, que pixel): una sola imagen con la capa y el muestreo.
  const bool to_sink=depth==0&&w.sink_affine>0&&W<=w.sink_affine&&H<=w.sink_affine;
  if(to_sink) {
   auto image=std::make_shared<p::DecodedImage>();
   image->width=W;image->height=H;image->pixels=layer.pixels;
   auto sample=std::make_shared<p::AffineSampling>();
   sample->a=inv.a;sample->b=inv.b;sample->c=inv.c;sample->d=inv.d;sample->e=inv.e;sample->f=inv.f;
   sample->scale=scale;sample->ox=ox;sample->oy=oy;sample->gx=sampler.gx;sample->gy=sampler.gy;sample->exact=use_exact;
   p::Image draw;draw.destination={float(L),float(Tt),float(Wd),float(Hd)};draw.source={0,0,float(W),float(H)};
   draw.opacity=1;draw.image=std::move(image);draw.affine=std::move(sample);
   replacement.push(std::move(draw),origin,tag);painted=true;w.used_sink_affine=true;
  }
  for(int ty=0;!to_sink&&ty<Hd;ty+=image_tile)for(int tx=0;tx<Wd;tx+=image_tile) {
   const int tw=std::min(image_tile,Wd-tx),th=std::min(image_tile,Hd-ty);
   auto image=std::make_shared<p::DecodedImage>();
   image->width=tw;image->height=th;image->pixels.resize(std::size_t(tw)*std::size_t(th)*4);
   bool any=false;
   for(int y=0;y<th;++y) {
    auto* row=image->pixels.data()+std::size_t(y)*std::size_t(tw)*4;
    sampler.row(L+tx,Tt+ty+y,tw,row);
    if(!any)for(int x=0;x<tw;++x)if(row[std::size_t(x)*4+3]){any=true;break;}
   }
   if(!any)continue;
   p::Image draw;draw.destination={float(L+tx),float(Tt+ty),float(tw),float(th)};draw.source={0,0,float(tw),float(th)};
   draw.opacity=1;draw.image=std::move(image);
   replacement.push(std::move(draw),origin,tag);painted=true;
  }
  if(!painted)replacement=Work{};
  else for(int k=0;k<cancels;++k)replacement.push(p::PopTransform{},origin,tag);
  if(!cache_key.empty()&&(!w.report||w.report->issue_count==issues_before)) {
   try {
    std::vector<std::shared_ptr<const p::DecodedImage>> sources;
    for(std::size_t k=i;k<=*end;++k)if(const auto* image=std::get_if<p::Image>(&w.commands[k]))if(image->image)sources.push_back(image->image);
    w.affine_cache->store(std::move(cache_key),replacement,std::move(sources),w.extra_work-work_before);
   } catch(...) {}
  }
  const auto inserted=replacement.commands.size();
  replace_range(w,i,*end+1,std::move(replacement));
  i+=inserted;--i; // salta lo insertado (sin ambitos abiertos); con nada, vuelve a mirar i
 }
 return std::nullopt;
}

// T2.2: la ultima lista preparada se conserva por superficie. La clave es la
// lista capturada tal cual (antes de escalar y resolver texto) escrita byte a
// byte, mas lo que cambia su preparacion: escala, banderas, anfitrion de texto
// y su generacion, y el informe de la captura. Un float se compara por sus
// bits, asi que -0 y 0 o dos NaN distintos solo cuestan un fallo, nunca un
// acierto falso. Solo se guarda un cuadro que salio bien a la primera (sin
// reintentos de diagnostico), porque los reintentos dependen del objetivo.
static_assert(sizeof(aether_rectf)==4*sizeof(float)&&sizeof(aether_corner_radii)==8*sizeof(float)&&
              sizeof(aether_transform_matrix)==6*sizeof(float),"tipos de la lista sin relleno");
static_assert(sizeof(aether_shadow)==4*sizeof(float)+sizeof(aether_color_rgba)+sizeof(aether_bool_t),"aether_shadow sin relleno");
static_assert(sizeof(aether_scrollbar_geometry_t)==2*sizeof(aether_bool_t)+5*sizeof(aether_rectf),"geometria sin relleno");

struct KeyWriter {
 std::vector<unsigned char>& out;
 void raw(const void* data,std::size_t n) {
  const auto at=out.size();out.resize(at+n);if(n)std::memcpy(out.data()+at,data,n);
 }
 template<class T> void pod(const T& v) {static_assert(std::is_trivially_copyable_v<T>);raw(&v,sizeof v);}
 void str(const std::string& v) {pod(std::uint64_t(v.size()));raw(v.data(),v.size());}
 void native(const std::optional<p::NativeText>& n) {
  pod(std::uint8_t(n.has_value()));
  if(n){pod(reinterpret_cast<std::uintptr_t>(n->run.get()));pod(n->baseline);}
 }
 // font-style y decoracion (ABI 0.51): tambien cambian lo que se pinta.
 template<class T> void decorated(const T& v) {
  pod(v.font_style);pod(v.decoration.lines);pod(v.decoration.style);pod(v.decoration.thickness);pod(v.decoration.color);
 }
 void command(const Command& c) {
  pod(std::uint32_t(c.index()));
  std::visit([&](const auto& v) {
   using T=std::decay_t<decltype(v)>;
   if constexpr(std::is_same_v<T,p::Fill>){pod(v.rect);pod(v.radii);pod(v.color);}
   else if constexpr(std::is_same_v<T,p::Stroke>){pod(v.rect);pod(v.radii);pod(v.stroke_width);pod(v.color);}
   else if constexpr(std::is_same_v<T,p::Text>){str(v.text);pod(v.rect);str(v.font_family);pod(v.font_size);pod(v.font_weight);pod(v.text_align);pod(v.color);pod(v.wrap);native(v.native);decorated(v);
    pod(std::uint8_t(v.gradient!=nullptr));if(v.gradient)command(Command{*v.gradient});}
   else if constexpr(std::is_same_v<T,p::TextShadow>){str(v.text);pod(v.rect);str(v.font_family);pod(v.font_size);pod(v.font_weight);pod(v.text_align);pod(v.shadow);pod(v.wrap);native(v.native);decorated(v);}
   else if constexpr(std::is_same_v<T,p::PushClip>){pod(v.rect);pod(v.radii);}
   else if constexpr(std::is_same_v<T,p::PushTransform>){pod(v.matrix);}
   else if constexpr(std::is_same_v<T,p::BeginChunk>||std::is_same_v<T,p::EndChunk>){pod(v.id);}
   else if constexpr(std::is_same_v<T,p::BoxShadow>){pod(v.rect);pod(v.radii);pod(v.shadow);}
   else if constexpr(std::is_same_v<T,p::BorderGroup>){
    pod(v.outer);pod(v.inner);pod(v.outer_radii);pod(v.inner_radii);
    for(const auto& side:v.sides){pod(std::uint8_t(side.present));pod(side.style);pod(side.color);}
   }
   else if constexpr(std::is_same_v<T,p::BeginOpacity>){pod(v.id);pod(v.parent);pod(v.opacity);}
   else if constexpr(std::is_same_v<T,p::EndOpacity>){pod(v.id);}
   else if constexpr(std::is_same_v<T,p::PushScroll>){pod(v.id);pod(v.x);pod(v.y);}
   else if constexpr(std::is_same_v<T,p::ScrollChrome>){pod(v.geometry);}
   else if constexpr(std::is_same_v<T,p::LinearGradientFill>){
    pod(v.rect);pod(v.gradient_rect);pod(v.radii);pod(v.direction_x);pod(v.direction_y);pod(v.opacity);
    pod(std::uint64_t(v.stops.size()));for(const auto& stop:v.stops){pod(stop.offset);pod(stop.color);}
   }
   else if constexpr(std::is_same_v<T,p::BackdropFilter>){pod(v.rect);pod(v.radii);pod(std::uint64_t(v.steps.size()));for(const auto& s:v.steps){pod(s.kind);pod(s.amount);}}
   else if constexpr(std::is_same_v<T,p::Image>){pod(v.destination);pod(v.source);pod(v.opacity);pod(reinterpret_cast<std::uintptr_t>(v.image.get()));}
   else {static_assert(std::is_empty_v<T>,"comando nuevo: anadir sus campos a la clave");}
  },c);
 }
};

void write_scope_key(std::vector<unsigned char>& out,const Work& w,std::size_t from,std::size_t to) {
 KeyWriter k{out};
 k.pod(std::uint64_t(to-from));
 for(std::size_t i=from;i<to;++i){k.command(w.commands[i]);k.pod(w.origin[i]);k.pod(w.tag[i]);k.pod(w.spacing[i]);}
}

void write_key(std::vector<unsigned char>& out,const Work& w,const Report& captured,TextHost* host,std::uint32_t flags,float device_scale) {
 out.clear();
 KeyWriter k{out};
 k.pod(flags);k.pod(device_scale);
 k.pod(reinterpret_cast<std::uintptr_t>(host));k.pod(host?host->generation():std::uint64_t(0));
 k.pod(captured.commands);k.pod(captured.text_commands);k.pod(captured.glyphs);k.pod(captured.missing_glyphs);
 k.pod(captured.degraded);k.pod(captured.dropped);k.pod(captured.retries);k.pod(captured.first_issue_index);
 k.pod(captured.first_issue_tag);k.pod(captured.first_issue_reason);k.pod(captured.issue_count);
 k.pod(std::uint64_t(captured.issues.size()));
 for(const auto& issue:captured.issues){k.pod(issue.index);k.pod(issue.tag);k.pod(issue.reason);k.pod(issue.action);}
 k.pod(std::uint64_t(w.commands.size()));
 for(std::size_t i=0;i<w.commands.size();++i){k.command(w.commands[i]);k.pod(w.origin[i]);k.pod(w.tag[i]);k.pod(w.spacing[i]);}
}

class PreparedListCache final : public RasterCacheSlot {
public:
 static constexpr std::size_t key_budget=8u<<20;
 std::vector<unsigned char> key,next;
 bool valid{};
 Report report;
 std::optional<p::PreparedFrame> prepared;
 std::vector<std::shared_ptr<const text::GlyphMaskA8>> masks;
 // Imagenes de origen de la lista guardada: la clave las identifica por
 // direccion y el cuadro preparado puede llevar solo sus copias reducidas.
 std::vector<std::shared_ptr<const p::DecodedImage>> sources;
 std::uint64_t hits{},stores{};
 // Distinta para cada cuadro guardado (y entre superficies): el nucleo la usa
 // para saber que el cuadro preparado y las mascaras no cambiaron y que su plan
 // de dibujo anterior sigue valiendo.
 std::uint64_t identity{};
 static std::uint64_t next_identity() noexcept {static std::atomic<std::uint64_t> counter{0};return counter.fetch_add(1,std::memory_order_relaxed)+1;}
 // No se vacian con drop(): sus entradas no dependen del cuadro guardado.
 AffineCache affine;
 text_effects::Cache effects;
 std::uint64_t extra_work{}; // trabajo de las capas afines del cuadro guardado
 void drop() noexcept {valid=false;prepared.reset();masks.clear();sources.clear();report.issues.clear();identity=0;extra_work=0;}
};

PreparedListCache* prepared_cache(FrameStore& store) noexcept {
 if(!store.raster_cache(CacheSlot::prepared_list)) {
  try {store.set_raster_cache(CacheSlot::prepared_list,std::make_unique<PreparedListCache>());} catch(...) {return nullptr;}
 }
 return dynamic_cast<PreparedListCache*>(store.raster_cache(CacheSlot::prepared_list));
}

}

std::uint64_t affine_cache_hits(FrameStore& store) noexcept {
 const auto* cache=dynamic_cast<PreparedListCache*>(store.raster_cache(CacheSlot::prepared_list));
 return cache?cache->affine.hits:0;
}
TextEffectCounts text_effect_counts(FrameStore& store) noexcept {
 const auto* cache=dynamic_cast<PreparedListCache*>(store.raster_cache(CacheSlot::prepared_list));
 return cache?TextEffectCounts{cache->effects.hits(),cache->effects.stores()}:TextEffectCounts{};
}

Outcome render_display_list(FrameStore& store,aether_display_list_t list,TextHost* host,std::uint32_t flags,float device_scale,Report& report,
 const html_ltr::ImageRegistry* images,PreparedSink* sink) noexcept {
 report=Report{};
 std::optional<std::size_t> cursor;
 try {
  if(!list)return {p::Error{ErrorCode::INVALID_LIST}};
  Work work;work.report=&report;work.diagnostic=(flags&diagnostic_flag)!=0;work.images=images;
  work.sink_affine=sink&&!(flags&cpu_affine_flag)&&!(flags&reference_flag)?std::max(0,sink->affine_layer_limit()):0;
  if(auto error=capture(list,work))return {error}; // capture ya anoto el comando y su motivo
  if(!(device_scale>=0.25f&&device_scale<=16))return {p::Error{ErrorCode::NUMERIC_RANGE}};
  // El oraculo nunca usa la cache: sigue siendo el camino completo.
  // T6.16: con receptor (la GPU) la cache tambien sirve: un cuadro igual al
  // anterior no se vuelve a preparar, lo pinta el receptor desde la cache.
  PreparedListCache* cache=(flags&reference_flag)?nullptr:prepared_cache(store);
  bool keyed=false;
  if(cache) {
   try {write_key(cache->next,work,report,host,flags,device_scale);keyed=cache->next.size()<=PreparedListCache::key_budget;}
   catch(...) {cache->drop();}
   if(keyed&&cache->valid&&cache->next==cache->key) {
    Report captured=std::move(report);
    report=cache->report;report.reused_preparation=true;
    if(sink&&(sink->still_showing()||sink->paint(*cache->prepared,cache->masks))){++cache->hits;report.raster_work=cache->extra_work;return {std::nullopt,software::Result{}};}
    const auto result=software::render_general(store,*cache->prepared,cache->masks,nullptr,false,cache->identity);
    report.raster_work=result.pixel_budget+cache->extra_work; // capas de los ambitos afines, como al guardarlo
    if(result.status==software::Status::ok){++cache->hits;return {std::nullopt,result};}
    // El objetivo cambio lo bastante para que falle: se repite el camino completo.
    report=std::move(captured);cache->drop();
   }
  }
  std::vector<std::shared_ptr<const p::DecodedImage>> sources;
  if(keyed)for(const auto& c:work.commands)if(const auto* image=std::get_if<p::Image>(&c))if(image->image)sources.push_back(image->image);
  flatten(work,Similarity{double(device_scale),0,0,device_scale!=1});
  {
   Viewport viewport;
   if(store.current_viewport(viewport)!=FrameStatus::ok)return {std::nullopt,software::Result{software::Status::frame_failed}};
   if(cache){cache->affine.begin_frame();work.affine_cache=&cache->affine;cache->effects.begin_frame();work.effects=&cache->effects;}
   work.width=viewport.width;work.height=viewport.height;
   if(auto failed=paint_affine(work,host,flags,0,viewport.width,viewport.height)){if(cache)cache->drop();return *failed;}
  }
  normalize(work);
  reduce_images(work);
  auto masks=resolve_text(work,host);
  if(work.decoration_limit) {
   const auto [index,tag]=*work.decoration_limit;
   work.rejected(index,tag,Reason::limit);
   if(cache)cache->drop();
   return {p::Error{ErrorCode::LIMIT_EXCEEDED,std::size_t(index),int(tag)}};
  }
  // T2.5: el cuadro nuevo lleva identidad desde su primer render, para que el
  // nucleo guarde su plan, y el guardado en la cache sigue vivo durante el
  // render: su plan sirve para comparar y repintar solo lo que cambia.
  const std::uint64_t fresh_identity=cache&&keyed?PreparedListCache::next_identity():0;
  const std::uint64_t previous_identity=cache&&cache->valid&&cache->prepared?cache->identity:0;
  constexpr std::uint32_t max_retries=256;
  for(;;) {
   p::Snapshot snapshot;snapshot.commands=work.commands;snapshot.native_text_required=false;
   auto prepared=p::prepare(snapshot);
   if(auto* error=std::get_if<p::Error>(&prepared)) {
    const bool located=error->index&&*error->index<work.origin.size();
    const auto why=located?why_rejected(work,*error->index,from_code(error->code)):from_code(error->code);
    const bool fixable=error->code==ErrorCode::INVALID_PAYLOAD||error->code==ErrorCode::NUMERIC_RANGE||error->code==ErrorCode::UNSUPPORTED_TAG;
    if(work.diagnostic&&fixable&&error->index&&report.retries<max_retries&&degrade(work,*error->index,why)){++report.retries;continue;}
    if(located)work.rejected(work.origin[*error->index],work.tag[*error->index],why);
    if(cache)cache->drop();
    return {*error};
   }
   const bool first_try=report.retries==0;
   // T6.16: el receptor (la GPU) pinta el cuadro si puede; si no, la CPU.
   if(sink&&sink->paint(std::get<p::PreparedFrame>(prepared),masks)) {
    // Se guarda sin identidad: la CPU no pinto este cuadro, asi que su plan no
    // puede servir de base al repintado parcial de un cuadro siguiente.
    report.raster_work=work.extra_work;
    if(cache) {
     cache->drop();
     if(keyed&&report.retries==0) {
      try {
       cache->report=report;
       cache->prepared.emplace(std::move(std::get<p::PreparedFrame>(prepared)));
       cache->masks=std::move(masks);
       cache->sources=std::move(sources);
       cache->key.swap(cache->next);
       cache->valid=true;++cache->stores;cache->identity=0;cache->extra_work=work.extra_work;
      } catch(...) {cache->drop();}
     }
    }
    return {std::nullopt,software::Result{}};
   }
   // T6.10: el receptor no pinto el cuadro y lleva capas afines sin
   // remuestrear, que la CPU no pinta: se repite con el remuestreo de la CPU.
   if(work.used_sink_affine) {
    if(cache)cache->drop();
    return render_display_list(store,list,host,flags|cpu_affine_flag,device_scale,report,images,sink);
   }
   const auto result=software::render_general(store,std::get<p::PreparedFrame>(prepared),masks,nullptr,(flags&reference_flag)!=0,
    first_try?fresh_identity:0,first_try?previous_identity:0);
   report.raster_work=result.pixel_budget+work.extra_work;
   if(result.status==software::Status::ok) {
    if(cache) {
     cache->drop();
     if(keyed&&report.retries==0) {
      try {
       cache->report=report;
       cache->prepared.emplace(std::move(std::get<p::PreparedFrame>(prepared)));
       cache->masks=std::move(masks);
       cache->sources=std::move(sources);
       cache->key.swap(cache->next);
       cache->valid=true;++cache->stores;cache->identity=fresh_identity;cache->extra_work=work.extra_work;
      } catch(...) {cache->drop();}
     }
    }
    return {std::nullopt,result};
   }
   const auto index=result.command_index;
   const auto why=why_rejected(work,index,from_result(result));
   // limit_exceeded: el presupuesto de trabajo del kernel es acumulado; en modo
   // diagnostico se abarata o se omite el comando que lo agota y se sigue.
   const bool fixable=result.status==software::Status::unsupported||result.status==software::Status::numeric_error||
                      result.status==software::Status::missing_mask||result.status==software::Status::limit_exceeded;
   if(work.diagnostic&&fixable&&report.retries<max_retries&&degrade(work,index,why)){++report.retries;continue;}
   if(index<work.origin.size())work.rejected(work.origin[index],work.tag[index],why);
   if(cache)cache->drop();
   return {std::nullopt,result};
  }
 } catch(const std::bad_alloc&) {
  return {p::Error{ErrorCode::OUT_OF_MEMORY,cursor}};
 } catch(...) {
  // ShapedRun / GlyphMaskA8 lanzan invalid_argument ante limites de transporte.
  return {p::Error{ErrorCode::LIMIT_EXCEEDED,cursor}};
 }
}
}
