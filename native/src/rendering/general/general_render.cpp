#include "general_render.h"
#include "../display_list_types.h"
#include "aether/rendering/preparation/public_geometry.hpp"
#include "../text/shaped_run.h"
#include "../text/glyph_mask_a8.h"
#include "../software/border_math.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <new>
#include <memory>
#include <optional>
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
    if(!w.diagnostic)return fail(ErrorCode::UNSUPPORTED_TAG,i,Reason::text_gradient);
    // Texto con gradiente -> color medio de las paradas (aproximacion declarada).
    const auto& g=c.data.draw_text_gradient;spacing=g.letter_spacing;
    p::Color mean{0,0,0,0};
    const int n=g.gradient.stops?std::max(0,g.gradient.stop_count):0;
    for(int k=0;k<n;++k){const auto& col=g.gradient.stops[k].color;mean.r+=col.r*col.a;mean.g+=col.g*col.a;mean.b+=col.b*col.a;mean.a+=col.a;}
    if(n&&mean.a>0){mean.r/=mean.a;mean.g/=mean.a;mean.b/=mean.a;mean.a=mean.a/float(n)*std::clamp(g.opacity,0.f,1.f);}
    else {w.dropped(index,tag,Reason::text_gradient);continue;}
    const auto unit=[](float v){return std::isfinite(v)?std::clamp(v,0.f,1.f):0.f;};
    mean={unit(mean.r),unit(mean.g),unit(mean.b),unit(mean.a)};
    made=p::Text{std::move(text),g.rect,std::move(family),g.font_size,g.font_weight,g.text_align,mean,AETHER_FALSE,std::nullopt,font_style,deco};
    approximated=Reason::text_gradient;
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
  case AETHER_PAINT_DRAW_BACKGROUND_IMAGE:
  case AETHER_PAINT_APPLY_BACKDROP_FILTER:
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
// En modo diagnostico, una matriz que no es escala uniforme (rotacion, sesgo,
// escala distinta por eje) se aproxima por la escala uniforme de igual area
// alrededor de su punto fijo, de modo que el contenido se queda en su sitio en
// vez de desplazarse con la parte de traslacion de la matriz.
struct Similarity { double s{1},tx{},ty{}; bool active{}; };
bool uniform_scale(const p::Matrix& m) noexcept {
 return std::isfinite(m.m11)&&std::isfinite(m.dx)&&std::isfinite(m.dy)&&m.m12==0&&m.m21==0&&m.m11==m.m22&&m.m11>0;
}
std::optional<Similarity> approximate(const p::Matrix& m) noexcept {
 for(const float v:{m.m11,m.m12,m.m21,m.m22,m.dx,m.dy})if(!std::isfinite(v))return {};
 const double a=m.m11,b=m.m21,c=m.m12,d=m.m22; // x'=a*x+b*y+dx, y'=c*x+d*y+dy
 const double area=std::abs(a*d-b*c);
 const double s=area>1e-12?std::sqrt(area):1;
 if(!(s>1.0/1024&&s<1024))return {};
 // Punto fijo f: (I-L) f = t.
 const double ia=1-a,ib=-b,ic=-c,id=1-d,det=ia*id-ib*ic;
 if(std::abs(det)<1e-9)return Similarity{s,double(m.dx),double(m.dy),true};
 const double fx=(id*double(m.dx)-ib*double(m.dy))/det,fy=(ia*double(m.dy)-ic*double(m.dx))/det;
 return Similarity{s,(1-s)*fx,(1-s)*fy,true};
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
void flatten(Work& w,float device_scale) {
 std::vector<Similarity> stack;Similarity current;
 if(device_scale!=1)current={double(device_scale),0,0,true};
 for(std::size_t i=0;i<w.commands.size();++i) {
  auto& command=w.commands[i];
  if(auto* push=std::get_if<p::PushTransform>(&command)) {
   stack.push_back(current);
   const auto& m=push->matrix;
   std::optional<Similarity> inner;
   if(uniform_scale(m)){if(current.active||m.m11!=1)inner=Similarity{double(m.m11),double(m.dx),double(m.dy),true};}
   else if(w.diagnostic&&!translation(m)){inner=approximate(m);if(inner)w.degraded(i,Reason::transform);}
   if(!inner)continue; // traslacion fuera de un ambito escalado, o matriz que rechazara el kernel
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
  else if(auto* text=std::get_if<p::Text>(&command)){text->rect=scaled(text->rect,k);text->font_size=float(text->font_size*k.s);text->decoration.thickness=float(text->decoration.thickness*k.s);w.spacing[i]=float(w.spacing[i]*k.s);}
  else if(auto* text_shadow=std::get_if<p::TextShadow>(&command)){text_shadow->rect=scaled(text_shadow->rect,k);text_shadow->font_size=float(text_shadow->font_size*k.s);text_shadow->decoration.thickness=float(text_shadow->decoration.thickness*k.s);scale_shadow(text_shadow->shadow,k);w.spacing[i]=float(w.spacing[i]*k.s);}
  else if(auto* image=std::get_if<p::Image>(&command)){image->destination=scaled(image->destination,k);}
 }
}

// ---- 2. Normalizacion -----------------------------------------------------------
// El kernel rechaza geometria fuera de +-65536 px. Un rectangulo sin radios se
// puede recortar a una caja mucho mayor que cualquier superficie (8192 px) sin
// cambiar un solo pixel visible.
constexpr float far_limit=30000;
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
   if(s.blur_radius>0&&s.blur_radius<1){s.blur_radius=0;changed=Reason::box_shadow_range;}
   // T4.2: el kernel pinta la sombra exterior con radios si caben en la caja;
   // si no caben, o sin la capacidad, el diagnostico la deja rectangular.
   if((min_radius(shadow->radii)!=0||!uniform(shadow->radii))&&!exact_uneven(shadow->radii,shadow->rect,software::capabilities().rounded_shadows)){shadow->radii=all(0);changed=Reason::box_shadow_rounded;}
   if(changed!=Reason::none)w.degraded(i,changed);
  } else if(auto* text_shadow=std::get_if<p::TextShadow>(&command)) {
   const auto& s=text_shadow->shadow;
   if(w.diagnostic&&(s.inset||s.spread_radius!=0||s.blur_radius!=0||std::abs(s.offset_x)>8192||std::abs(s.offset_y)>8192)) {
    w.dropped(w.origin[i],w.tag[i],(s.inset||s.spread_radius!=0||s.blur_radius!=0)?Reason::text_shadow_blur:Reason::geometry_range);w.erase(i--);continue;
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
struct Placed { std::shared_ptr<const text::ShapedRun> run; float baseline{}; };
struct TextInput { const std::string* text; p::Rect rect; const std::string* family; float font_size; std::int32_t weight,align; float spacing; double extra_x,extra_y; std::int32_t style{}; };
// Convierte una linea en uno o mas runs (uno por cara) ya colocados en la
// rejilla de dispositivo: linea base en pixel entero, pluma en cuartos de pixel.
// Memoria de trabajo de `place` que se conserva entre lineas del mismo cuadro,
// para no reservar y hacer crecer los mismos vectores en cada comando de texto.
struct PlaceScratch {
 struct Pending { TextHost::Face* face{}; std::vector<text::Glyph> glyphs; std::vector<std::int64_t> at; };
 std::vector<Pending> runs; std::size_t used{};
 std::vector<std::int64_t> at;
};
bool place(TextHost& host,const TextInput& in,double dx,double dy,std::int32_t& size_26_6,
           TextHost::LineGeometry& geometry,std::vector<Placed>& out,PointerSet& seen,
           std::vector<std::shared_ptr<const text::GlyphMaskA8>>& masks,Report& report,PlaceScratch& scratch,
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
  if(!g.drawable)continue;
  if(scratch.used==0||runs[scratch.used-1].face!=g.face) {
   if(scratch.used==runs.size())runs.emplace_back();
   auto& fresh=runs[scratch.used++];fresh.face=g.face;fresh.glyphs.clear();fresh.at.clear();
  }
  auto& current=runs[scratch.used-1];
  current.glyphs.push_back({g.glyph,g.cluster,0,0,0,std::int32_t(std::clamp<std::int64_t>(rise,-65536LL*64,65536LL*64))});current.at.push_back(at);
 }
 for(std::size_t r=0;r<scratch.used;++r) {
  auto& pending=runs[r];
  auto font=host.instance(*pending.face,size_26_6);
  std::vector<text::Glyph> kept;kept.reserve(pending.glyphs.size());
  auto& at=scratch.at;at.clear();
  for(std::size_t k=0;k<pending.glyphs.size();++k) {
   const auto phase=unsigned(((pending.at[k]%64)+64)%64);
   auto mask=host.mask(*pending.face,font,std::uint16_t(pending.glyphs[k].id),phase);
   if(!mask){++report.missing_glyphs;continue;}
   if(line_masks&&(line_masks->empty()||line_masks->back()!=mask))line_masks->push_back(mask);
   if(seen.insert(mask.get()))masks.push_back(std::move(mask));
   kept.push_back(pending.glyphs[k]);at.push_back(pending.at[k]);
  }
  if(kept.empty())continue;
  const std::int64_t first=at.front();
  for(std::size_t k=0;k<kept.size();++k) {
   const auto offset_x=first-kernel_x,offset_y=kernel_y-baseline_y+std::int64_t(kept[k].offset_y);
   const auto advance=k+1<kept.size()?at[k+1]-at[k]:0;
   if(std::abs(offset_x)>65536LL*64||std::abs(offset_y)>65536LL*64||std::abs(advance)>65536LL*64)return false;
   kept[k].offset_x=std::int32_t(offset_x);kept[k].offset_y=std::int32_t(offset_y);kept[k].advance_x=std::int32_t(advance);
  }
  report.glyphs+=std::uint32_t(kept.size());
  out.push_back({std::make_shared<const text::ShapedRun>(std::move(font),*in.text,std::move(kept),run_metrics),absolute});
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
// Sustituye cada Text / TextShadow por sus runs resueltos. Devuelve las mascaras.
std::vector<std::shared_ptr<const text::GlyphMaskA8>> resolve_text(Work& w,TextHost* host) {
 std::vector<std::shared_ptr<const text::GlyphMaskA8>> masks;
 PointerSet local_seen;
 PointerSet& seen=host?host->frame_masks():local_seen;
 seen.reset();
 Work next;next.report=w.report;next.diagnostic=w.diagnostic;
 next.reserve(w.commands.size());
 if(host)host->trim_caches();
 Displacement displacement;
 PlaceScratch scratch;std::vector<Placed> placed;
 std::string key;std::vector<std::shared_ptr<const text::GlyphMaskA8>> line_masks;
 for(std::size_t i=0;i<w.commands.size();++i) {
  auto& command=w.commands[i];
  displacement.apply(command);
  const auto* t=std::get_if<p::Text>(&command);
  const auto* sh=std::get_if<p::TextShadow>(&command);
  if(!t&&!sh){next.push(std::move(command),w.origin[i],w.tag[i]);continue;}
  placed.clear();std::int32_t size_26_6=0;bool ok=false;TextHost::LineGeometry geometry{};
  if(host&&!host->empty()) {
   const TextInput input=t?TextInput{&t->text,t->rect,&t->font_family,t->font_size,t->font_weight,t->text_align,w.spacing[i],0,0,t->font_style}
                          :TextInput{&sh->text,sh->rect,&sh->font_family,sh->font_size,sh->font_weight,sh->text_align,w.spacing[i],0,0,sh->font_style};
   // La sombra desplaza el origen dentro del kernel; el destino ya lo incluye.
   TextInput shifted=input;
   if(sh){shifted.extra_x=double(sh->shadow.offset_x);shifted.extra_y=double(sh->shadow.offset_y);}
   // Linea ya colocada en un cuadro anterior con las mismas entradas: se
   // reutilizan sus runs y sus mascaras, que son identicos (T2.3).
   line_key(key,shifted,displacement.x(),displacement.y());
   if(const auto* kept=host->find_line(key)) {
    for(const auto& r:kept->runs)placed.push_back({r.first,r.second});
    for(const auto& m:kept->masks)if(seen.insert(m.get()))masks.push_back(m);
    size_26_6=kept->size_26_6;geometry=kept->geometry;w.report->glyphs+=kept->glyphs;w.report->missing_glyphs+=kept->missing;ok=true;
   } else {
    const auto glyphs_before=w.report->glyphs,missing_before=w.report->missing_glyphs;
    line_masks.clear();
    ok=place(*host,shifted,displacement.x(),displacement.y(),size_26_6,geometry,placed,seen,masks,*w.report,scratch,&line_masks);
    if(ok) {
     TextHost::PlacedLine line;
     line.runs.reserve(placed.size());
     for(const auto& r:placed)line.runs.emplace_back(r.run,r.baseline);
     std::sort(line_masks.begin(),line_masks.end());
     line_masks.erase(std::unique(line_masks.begin(),line_masks.end()),line_masks.end());
     line.masks=line_masks;
     line.size_26_6=size_26_6;line.geometry=geometry;line.glyphs=w.report->glyphs-glyphs_before;line.missing=w.report->missing_glyphs-missing_before;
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
  if(decoration.lines&&!decorate(next,decoration,line_color,geometry,displacement.x(),displacement.y(),w.origin[i],w.tag[i],false))too_many();
  for(auto& run:placed) {
   if(t){auto copy=*t;copy.font_size=float(size_26_6)/64.f;copy.wrap=AETHER_FALSE;copy.native=p::NativeText{std::move(run.run),run.baseline};next.push(std::move(copy),w.origin[i],w.tag[i]);}
   else {auto copy=*sh;copy.font_size=float(size_26_6)/64.f;copy.wrap=AETHER_FALSE;copy.native=p::NativeText{std::move(run.run),run.baseline};next.push(std::move(copy),w.origin[i],w.tag[i]);}
  }
  if(decoration.lines&&!decorate(next,decoration,line_color,geometry,displacement.x(),displacement.y(),w.origin[i],w.tag[i],true))too_many();
 }
 w.commands=std::move(next.commands);w.origin=std::move(next.origin);w.tag=std::move(next.tag);w.spacing=std::move(next.spacing);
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
  if(s.inset||s.spread_radius!=0||s.blur_radius!=0)return Reason::text_shadow_blur;
  return t->native?Reason::none:Reason::text_not_resolved;
 }
 if(const auto* f=std::get_if<p::Fill>(&c))return uniform(f->radii)?Reason::none:Reason::nonuniform_radii;
 if(const auto* f=std::get_if<p::Stroke>(&c))return uniform(f->radii)?Reason::none:Reason::nonuniform_radii;
 if(const auto* f=std::get_if<p::LinearGradientFill>(&c))return uniform(f->radii)?Reason::none:Reason::nonuniform_radii;
 if(const auto* k=std::get_if<p::PushClip>(&c))return !uniform(k->radii)?Reason::nonuniform_radii:rounded(k->radii)?Reason::rounded_clip:Reason::none;
 if(const auto* m=std::get_if<p::PushTransform>(&c))return translation(m->matrix)?Reason::none:Reason::transform;
 if(const auto* b=std::get_if<p::BoxShadow>(&c)) {
  const auto& s=b->shadow;
  if(s.inset)return Reason::box_shadow_inset;
  if(rounded(b->radii)&&!exact_uneven(b->radii,b->rect,software::capabilities().rounded_shadows))return Reason::box_shadow_rounded;
  if(s.blur_radius>64||(s.blur_radius>0&&s.blur_radius<1)||std::abs(s.spread_radius)>8192||std::abs(s.offset_x)>8192||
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
  std::holds_alternative<p::Image>(command);
 if(!draw)return false;
 // Primero la forma barata (sin radios); si aun asi no entra, se omite.
 const auto square=[&](p::Radii& radii){if(min_radius(radii)==0&&uniform(radii))return false;radii=all(0);w.degraded(i,why);return true;};
 if(auto* fill=std::get_if<p::Fill>(&command);fill&&square(fill->radii))return true;
 if(auto* stroke=std::get_if<p::Stroke>(&command);stroke&&square(stroke->radii))return true;
 if(auto* gradient=std::get_if<p::LinearGradientFill>(&command);gradient&&square(gradient->radii))return true;
 w.dropped(w.origin[i],w.tag[i],why);w.erase(i);
 return true;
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
 void command(const Command& c) {
  pod(std::uint32_t(c.index()));
  std::visit([&](const auto& v) {
   using T=std::decay_t<decltype(v)>;
   if constexpr(std::is_same_v<T,p::Fill>){pod(v.rect);pod(v.radii);pod(v.color);}
   else if constexpr(std::is_same_v<T,p::Stroke>){pod(v.rect);pod(v.radii);pod(v.stroke_width);pod(v.color);}
   else if constexpr(std::is_same_v<T,p::Text>){str(v.text);pod(v.rect);str(v.font_family);pod(v.font_size);pod(v.font_weight);pod(v.text_align);pod(v.color);pod(v.wrap);native(v.native);}
   else if constexpr(std::is_same_v<T,p::TextShadow>){str(v.text);pod(v.rect);str(v.font_family);pod(v.font_size);pod(v.font_weight);pod(v.text_align);pod(v.shadow);pod(v.wrap);native(v.native);}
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
   else if constexpr(std::is_same_v<T,p::Image>){pod(v.destination);pod(v.source);pod(v.opacity);pod(reinterpret_cast<std::uintptr_t>(v.image.get()));}
   else {static_assert(std::is_empty_v<T>,"comando nuevo: anadir sus campos a la clave");}
  },c);
 }
};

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
 std::uint64_t hits{},stores{};
 // Distinta para cada cuadro guardado (y entre superficies): el nucleo la usa
 // para saber que el cuadro preparado y las mascaras no cambiaron y que su plan
 // de dibujo anterior sigue valiendo.
 std::uint64_t identity{};
 static std::uint64_t next_identity() noexcept {static std::atomic<std::uint64_t> counter{0};return counter.fetch_add(1,std::memory_order_relaxed)+1;}
 void drop() noexcept {valid=false;prepared.reset();masks.clear();report.issues.clear();identity=0;}
};

PreparedListCache* prepared_cache(FrameStore& store) noexcept {
 if(!store.raster_cache(CacheSlot::prepared_list)) {
  try {store.set_raster_cache(CacheSlot::prepared_list,std::make_unique<PreparedListCache>());} catch(...) {return nullptr;}
 }
 return dynamic_cast<PreparedListCache*>(store.raster_cache(CacheSlot::prepared_list));
}

}

Outcome render_display_list(FrameStore& store,aether_display_list_t list,TextHost* host,std::uint32_t flags,float device_scale,Report& report) noexcept {
 report=Report{};
 std::optional<std::size_t> cursor;
 try {
  if(!list)return {p::Error{ErrorCode::INVALID_LIST}};
  Work work;work.report=&report;work.diagnostic=(flags&diagnostic_flag)!=0;
  if(auto error=capture(list,work))return {error}; // capture ya anoto el comando y su motivo
  if(!(device_scale>=0.25f&&device_scale<=16))return {p::Error{ErrorCode::NUMERIC_RANGE}};
  // El oraculo nunca usa la cache: sigue siendo el camino completo.
  PreparedListCache* cache=(flags&reference_flag)?nullptr:prepared_cache(store);
  bool keyed=false;
  if(cache) {
   try {write_key(cache->next,work,report,host,flags,device_scale);keyed=cache->next.size()<=PreparedListCache::key_budget;}
   catch(...) {cache->drop();}
   if(keyed&&cache->valid&&cache->next==cache->key) {
    Report captured=std::move(report);
    report=cache->report;report.reused_preparation=true;
    const auto result=software::render_general(store,*cache->prepared,cache->masks,nullptr,false,cache->identity);
    report.raster_work=result.pixel_budget;
    if(result.status==software::Status::ok){++cache->hits;return {std::nullopt,result};}
    // El objetivo cambio lo bastante para que falle: se repite el camino completo.
    report=std::move(captured);cache->drop();
   }
  }
  flatten(work,device_scale);
  normalize(work);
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
   const auto result=software::render_general(store,std::get<p::PreparedFrame>(prepared),masks,nullptr,(flags&reference_flag)!=0,
    first_try?fresh_identity:0,first_try?previous_identity:0);
   report.raster_work=result.pixel_budget;
   if(result.status==software::Status::ok) {
    if(cache) {
     cache->drop();
     if(keyed&&report.retries==0) {
      try {
       cache->report=report;
       cache->prepared.emplace(std::move(std::get<p::PreparedFrame>(prepared)));
       cache->masks=std::move(masks);
       cache->key.swap(cache->next);
       cache->valid=true;++cache->stores;cache->identity=fresh_identity;
      } catch(...) {cache->drop();}
     }
    }
    return {std::nullopt,result};
   }
   const auto index=result.command_index;
   const auto why=why_rejected(work,index,from_status(result.status));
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
