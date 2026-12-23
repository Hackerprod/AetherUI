// Resolvedor: cuadro preparado -> cuadro resuelto (T1.2, primer paso).
//
// Traduce los eventos de un PreparedFrame a las tablas de resolved::Frame.
// No decide nada que dependa de un backend: no cobra trabajo, no rechaza por
// lo que un rasterizador sepa o no pintar y no toca píxeles. Solo falla por
// motivos que valen para cualquier backend (texto sin conformar, datos
// incoherentes, límites del formato).
//
// Cada evento de dibujo produce una operación y cada operación y cada nodo
// recuerdan el evento del que salen (`source`), de modo que un backend puede
// recorrer el cuadro en el orden original. Quién lo consume: el lector del
// backend de CPU (software/resolved_plan.h, opción AETHER_RESOLVED_PLAN).
#ifndef AETHER_RENDERING_RESOLVED_RESOLVE_H
#define AETHER_RENDERING_RESOLVED_RESOLVE_H

#include "resolved_frame.h"
#include <cmath>
#include "../text/shaped_run.h"
#include <aether/rendering/preparation/paint_snapshot.hpp>
#include <algorithm>
#include <map>
#include <utility>
#include <variant>

namespace aether::rendering::resolved {

enum class ResolveError : std::uint8_t { text_not_resolved = 1, invalid, limit };
// `source` es el índice del evento que no se pudo traducir.
struct ResolveFailure { ResolveError code{}; std::size_t source{}; };
using ResolveResult = std::variant<Frame, ResolveFailure>;
// Enlaces de recursos, transitorios hasta el gestor de recursos (T1.6): la
// fila i de `images` es el contenido de la imagen i del cuadro. Las tiradas
// de glifos se enlazan por `Operation::source` con el texto preparado.
struct Bindings { std::vector<std::shared_ptr<const preparation::DecodedImage>> images; };

namespace detail {
namespace prep = aether::rendering::preparation;
inline Rect to_rect(const prep::Rect& r) noexcept { return {r.x, r.y, r.width, r.height}; }
inline Radii to_radii(const prep::Radii& r) noexcept {
 return {{r.top_left_x,r.top_left_y},{r.top_right_x,r.top_right_y},{r.bottom_right_x,r.bottom_right_y},{r.bottom_left_x,r.bottom_left_y}};
}
inline Color to_color(const prep::Color& c) noexcept { return {c.r,c.g,c.b,c.a}; }
inline Paint solid(const prep::Color& c) noexcept { Paint p; p.color=to_color(c); return p; }
inline Matrix to_matrix(const prep::Matrix& m) noexcept { return {m.m11,m.m12,m.m21,m.m22,m.dx,m.dy}; }
// Caja en píxeles de dispositivo de un rectángulo local, recortada al padre.
inline Box device_box(const Rect& r,const Matrix& m,const Box& parent) noexcept {
 const double left=r.x,top=r.y,right=r.x+r.width,bottom=r.y+r.height;
 const double xs[4]={left,right,left,right},ys[4]={top,top,bottom,bottom};
 Box b{};
 for(int i=0;i<4;++i) {
  const double x=xs[i]*m.m11+ys[i]*m.m21+m.dx,y=xs[i]*m.m12+ys[i]*m.m22+m.dy;
  if(!i) b={x,y,x,y};
  else { b.left=std::min(b.left,x);b.top=std::min(b.top,y);b.right=std::max(b.right,x);b.bottom=std::max(b.bottom,y); }
 }
 const auto clamp=[](double v,double lo,double hi){ return v<lo?lo:(v>hi?hi:v); };
 return {clamp(b.left,parent.left,parent.right),clamp(b.top,parent.top,parent.bottom),
         clamp(b.right,parent.left,parent.right),clamp(b.bottom,parent.top,parent.bottom)};
}
inline std::uint64_t fnv(const unsigned char* p,std::size_t n,std::uint64_t h) noexcept {
 for(std::size_t i=0;i<n;++i) { h^=p[i]; h*=1099511628211ull; }
 return h;
}
// Identidad de 128 bits a partir de bytes cualesquiera. Transitorio: el
// gestor de recursos (T1.6) dará la identidad al registrar el recurso, sin
// recorrer su contenido en cada cuadro.
inline ResourceId content_id(const unsigned char* p,std::size_t n,std::uint64_t salt) noexcept {
 return {fnv(p,n,1469598103934665603ull^salt),fnv(p,n,0x9e3779b97f4a7c15ull+salt)};
}
// La fuente ya trae el SHA-256 de sus bytes: se usan sus primeros 128 bits.
inline ResourceId font_id(const std::string& digest) noexcept {
 const auto hex=[](char c)->int{ return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1; };
 ResourceId id{};
 if(digest.size()>=32) {
  bool all=true;
  for(int i=0;i<32&&all;++i) {
   const int v=hex(digest[std::size_t(i)]);
   if(v<0) all=false; else (i<16?id.high:id.low)=((i<16?id.high:id.low)<<4)|std::uint64_t(v);
  }
  if(all) return id;
 }
 return content_id(reinterpret_cast<const unsigned char*>(digest.data()),digest.size(),0);
}
}

inline ResolveResult resolve(const preparation::PreparedFrame& prepared,std::uint32_t width,std::uint32_t height,double device_scale,Bindings* bindings=nullptr) {
 namespace prep = aether::rendering::preparation;
 using namespace detail;
 Frame f; f.width=width; f.height=height; f.device_scale=device_scale;
 f.transforms.push_back({});
 const Box whole{0,0,double(width),double(height)};
 Index transform=0,clip=none;
 std::vector<Index> transform_scopes,clip_scopes,open_chunks;
 std::map<const text::FontInstance*,Index> fonts;
 std::map<const prep::DecodedImage*,Index> images;
 std::map<const text::ShapedRun*,std::pair<Index,std::uint32_t>> runs;
 const auto& events=prepared.events();
 if(events.size()>limits::max_operations) return ResolveFailure{ResolveError::limit,events.size()};

 for(std::size_t i=0;i<events.size();++i) {
  const auto& command=events[i].command;
  const auto fail=[i](ResolveError e){ return ResolveResult{ResolveFailure{e,i}}; };
  const auto emit=[&](OperationKind kind,Index payload,float opacity=1) {
   Operation o; o.kind=kind; o.transform=transform; o.clip=clip; o.payload=payload; o.opacity=opacity; o.source=std::uint32_t(i);
   f.operations.push_back(o);
  };
  const auto child=[&](const Matrix& local,Index scroll) {
   if(f.transforms.size()>=limits::max_nodes) return false;
   const Index parent=transform;
   f.transforms.push_back({parent,scroll,local,compose(local,f.transforms[parent].device),std::uint32_t(i)});
   transform_scopes.push_back(parent); transform=Index(f.transforms.size()-1);
   return true;
  };
  // Tirada de glifos compartida entre un texto y sus sombras.
  const auto glyph_run=[&](const prep::NativeText& native,double x,double y,const Paint& paint,double blur)->std::optional<ResolveError> {
   const auto& run=*native.run;
   auto found=runs.find(&run);
   if(found==runs.end()) {
    if(run.glyphs.size()>limits::max_run_glyphs||f.glyphs.size()+run.glyphs.size()>limits::max_frame_glyphs) return ResolveError::limit;
    const Index first=Index(f.glyphs.size());
    std::int64_t pen_x=0,pen_y=0;
    for(const auto& g:run.glyphs) {
     f.glyphs.push_back({g.id,double(pen_x+g.offset_x)/64.0,-double(pen_y+g.offset_y)/64.0});
     pen_x+=g.advance_x; pen_y+=g.advance_y;
    }
    found=runs.emplace(&run,std::pair<Index,std::uint32_t>{first,std::uint32_t(run.glyphs.size())}).first;
   }
   auto font=fonts.find(run.font.get());
   if(font==fonts.end()) {
    if(f.fonts.size()>=limits::max_resources) return ResolveError::limit;
    f.fonts.push_back({font_id(run.font->source_hash),run.font->face_index});
    font=fonts.emplace(run.font.get(),Index(f.fonts.size()-1)).first;
   }
   GlyphRun r; r.font=font->second; r.size=double(run.font->size_26_6)/64.0; r.style_flags=run.font->raster_flags;
   r.origin_x=x; r.origin_y=y; r.first_glyph=found->second.first; r.glyph_count=found->second.second; r.paint=paint; r.blur_radius=blur;
   f.glyph_runs.push_back(r); emit(OperationKind::glyphs,Index(f.glyph_runs.size()-1));
   return std::nullopt;
  };

  if(const auto* c=std::get_if<prep::PushTransform>(&command)) {
   if(!child(to_matrix(c->matrix),none)) return fail(ResolveError::limit);
  } else if(const auto* c=std::get_if<prep::PushScroll>(&command)) {
   if(f.scrolls.size()>=limits::max_nodes) return fail(ResolveError::limit);
   f.scrolls.push_back({c->id,c->x,c->y});
   if(!child(Matrix{1,0,0,1,-c->x,-c->y},Index(f.scrolls.size()-1))) return fail(ResolveError::limit);
  } else if(std::holds_alternative<prep::PopTransform>(command)||std::holds_alternative<prep::PopScroll>(command)) {
   if(transform_scopes.empty()) return fail(ResolveError::invalid);
   transform=transform_scopes.back(); transform_scopes.pop_back();
  } else if(const auto* c=std::get_if<prep::PushClip>(&command)) {
   if(f.clips.size()>=limits::max_nodes) return fail(ResolveError::limit);
   const Rect r=to_rect(c->rect);
   const Box parent=clip==none?whole:f.clips[clip].device_bounds;
   f.clips.push_back({clip,transform,r,to_radii(c->radii),device_box(r,f.transforms[transform].device,parent),std::uint32_t(i)});
   clip_scopes.push_back(clip); clip=Index(f.clips.size()-1);
  } else if(std::holds_alternative<prep::PopClip>(command)) {
   if(clip_scopes.empty()) return fail(ResolveError::invalid);
   clip=clip_scopes.back(); clip_scopes.pop_back();
  } else if(const auto* c=std::get_if<prep::BeginChunk>(&command)) {
   open_chunks.push_back(Index(f.chunks.size()));
   f.chunks.push_back({c->id,Index(f.operations.size()),0});
  } else if(std::holds_alternative<prep::EndChunk>(command)) {
   if(open_chunks.empty()) return fail(ResolveError::invalid);
   auto& chunk=f.chunks[open_chunks.back()]; open_chunks.pop_back();
   chunk.operation_count=std::uint32_t(f.operations.size()-chunk.first_operation);
  } else if(const auto* c=std::get_if<prep::BeginOpacity>(&command)) {
   f.layers.push_back({c->id,clip==none?whole:f.clips[clip].device_bounds});
   emit(OperationKind::begin_layer,Index(f.layers.size()-1),c->opacity);
  } else if(std::holds_alternative<prep::EndOpacity>(command)) {
   emit(OperationKind::end_layer,none);
  } else if(const auto* c=std::get_if<prep::Fill>(&command)) {
   f.fills.push_back({to_rect(c->rect),to_radii(c->radii),solid(c->color)});
   emit(OperationKind::fill,Index(f.fills.size()-1));
  } else if(const auto* c=std::get_if<prep::LinearGradientFill>(&command)) {
   if(c->stops.empty()) return fail(ResolveError::invalid);
   // Una sola parada sigue siendo un degradado: es el backend quien decide
   // si la pinta como color liso.
   Paint paint;
   if(c->stops.size()>limits::max_gradient_stops||f.stops.size()+c->stops.size()>limits::max_frame_gradient_stops) return fail(ResolveError::limit);
   const Index first=Index(f.stops.size());
   for(const auto& s:c->stops) f.stops.push_back({s.offset,to_color(s.color)});
   f.gradients.push_back({to_rect(c->gradient_rect),c->direction_x,c->direction_y,first,std::uint32_t(c->stops.size())});
   paint.kind=PaintKind::linear_gradient; paint.gradient=Index(f.gradients.size()-1);
   f.fills.push_back({to_rect(c->rect),to_radii(c->radii),paint});
   emit(OperationKind::fill,Index(f.fills.size()-1),c->opacity);
  } else if(const auto* c=std::get_if<prep::Stroke>(&command)) {
   // Un trazo sin grosor no pinta nada, pero se conserva: cada evento de
   // dibujo tiene su operación.
   f.strokes.push_back({to_rect(c->rect),to_radii(c->radii),c->stroke_width,solid(c->color)});
   emit(OperationKind::stroke,Index(f.strokes.size()-1));
  } else if(const auto* c=std::get_if<prep::BorderGroup>(&command)) {
   Borders b; b.outer=to_rect(c->outer); b.inner=to_rect(c->inner); b.outer_radii=to_radii(c->outer_radii); b.inner_radii=to_radii(c->inner_radii);
   for(std::size_t s=0;s<4;++s) if(c->sides[s].present) {
    // Un lado declarado lleva un estilo que pinta; `none` queda para el lado ausente.
    if(c->sides[s].style<=int(BorderStyle::hidden)||c->sides[s].style>int(BorderStyle::outset)) return fail(ResolveError::invalid);
    b.sides[s]={BorderStyle(c->sides[s].style),to_color(c->sides[s].color)};
   }
   f.borders.push_back(b); emit(OperationKind::borders,Index(f.borders.size()-1));
  } else if(const auto* c=std::get_if<prep::BoxShadow>(&command)) {
   const auto& s=c->shadow;
   f.shadows.push_back({to_rect(c->rect),to_radii(c->radii),s.offset_x,s.offset_y,s.blur_radius,s.spread_radius,to_color(s.color),s.inset!=0});
   emit(OperationKind::box_shadow,Index(f.shadows.size()-1));
  } else if(const auto* c=std::get_if<prep::Image>(&command)) {
   if(!c->image||c->image->width<=0||c->image->height<=0) return fail(ResolveError::invalid);
   auto found=images.find(c->image.get());
   if(found==images.end()) {
    if(f.images.size()>=limits::max_resources) return fail(ResolveError::limit);
    const auto& img=*c->image;
    f.images.push_back({img.content_high||img.content_low?ResourceId{img.content_high,img.content_low}:
                         content_id(img.pixels.data(),img.pixels.size(),(std::uint64_t(std::uint32_t(img.width))<<32)|std::uint32_t(img.height)),
                        std::uint32_t(img.width),std::uint32_t(img.height)});
    if(bindings) bindings->images.push_back(c->image);
    found=images.emplace(c->image.get(),Index(f.images.size()-1)).first;
   }
   ImageDraw draw{to_rect(c->destination),to_rect(c->source),found->second};
   if(const auto* a=c->affine.get()) {
    if(!(std::isfinite(a->a)&&std::isfinite(a->b)&&std::isfinite(a->c)&&std::isfinite(a->d)&&std::isfinite(a->e)&&std::isfinite(a->f)&&
         std::isfinite(a->scale)&&std::isfinite(a->ox)&&std::isfinite(a->oy)&&a->gx>=1&&a->gy>=1&&a->gx<=16&&a->gy<=16))
     return fail(ResolveError::invalid);
    draw.affine=true;draw.sample={a->a,a->b,a->c,a->d,a->e,a->f,a->scale,a->ox,a->oy,a->gx,a->gy,a->exact};
   }
   f.image_draws.push_back(draw);
   emit(OperationKind::image,Index(f.image_draws.size()-1),c->opacity);
  } else if(const auto* c=std::get_if<prep::BackdropFilter>(&command)) {
   if(c->steps.empty()) return fail(ResolveError::invalid);
   if(c->steps.size()>limits::max_filter_steps) return fail(ResolveError::limit);
   const Index first=Index(f.filter_steps.size());
   for(const auto& s:c->steps) f.filter_steps.push_back({FilterKind(s.kind),double(s.amount)});
   f.backdrops.push_back({to_rect(c->rect),to_radii(c->radii),first,std::uint32_t(c->steps.size())});
   emit(OperationKind::backdrop_filter,Index(f.backdrops.size()-1));
  } else if(const auto* c=std::get_if<prep::Text>(&command)) {
   if(!c->native||!c->native->run) return fail(ResolveError::text_not_resolved);
   if(const auto e=glyph_run(*c->native,c->rect.x,c->native->baseline,solid(c->color),0)) return fail(*e);
  } else if(const auto* c=std::get_if<prep::TextShadow>(&command)) {
   if(!c->native||!c->native->run) return fail(ResolveError::text_not_resolved);
   const auto& s=c->shadow;
   if(s.inset||s.spread_radius!=0) return fail(ResolveError::invalid); // una sombra de texto no tiene ni interior ni extensión
   if(const auto e=glyph_run(*c->native,double(c->rect.x)+s.offset_x,double(c->native->baseline)+s.offset_y,solid(s.color),s.blur_radius)) return fail(*e);
  } else {
   // ScrollChrome: la preparación ya lo expande a rellenos y no llega aquí.
   return fail(ResolveError::invalid);
  }
 }
 if(!transform_scopes.empty()||!clip_scopes.empty()||!open_chunks.empty()) return ResolveFailure{ResolveError::invalid,events.size()};
 return f;
}

} // namespace aether::rendering::resolved
#endif
