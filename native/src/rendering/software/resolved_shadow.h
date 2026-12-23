#pragma once
// Modo sombra de T1.2 (opcion de CMake AETHER_RESOLVED_SHADOW, apagada por
// defecto). Cada cuadro que pasa por el nucleo, venga de la lista general o
// de la ruta HTML directa, se traduce tambien al cuadro resuelto y se valida.
// No cambia lo que se pinta. Si el nucleo acepta un cuadro que el resolvedor
// no sabe expresar o que no valida, el proceso aborta con el motivo: es un
// defecto del formato o del resolvedor.
//
// Los cuadros de un tipo que el resolvedor todavia no lee (el cuadro propio
// de la ruta HTML directa, InteractionPreparedFrame) se cuentan aparte.
//
// Paso 3: ademas se anota una huella del plan de cada cuadro (estado, indice,
// trabajo, cuentas y lista de dibujo con su contenido). La suma de huellas de
// un proceso debe ser la misma con el plan hecho desde los eventos y con el
// plan hecho desde el cuadro resuelto (AETHER_RESOLVED_PLAN): se comparan las
// dos compilaciones prueba a prueba. Con el lector activo se comprueba tambien
// que cada comando rehecho es igual al evento original.
#include "software_renderer.h"
#include "../resolved/resolve.h"
#include "resolved_plan.h"
#include <cmath>
#include <cstring>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <type_traits>
namespace aether::rendering::software::resolved_shadow {
struct Totals {
 std::atomic<std::uint64_t> frames{},accepted{},unresolved{},invalid{},unread{},operations{},bytes{},glyphs{};
 std::atomic<std::uint64_t> plans{},plan_sum{},plans_ok{},from_resolved{},lowered_checked{};
 ~Totals() {
  if(plans.load()) std::fprintf(stderr,"resolved-shadow: planes=%llu aceptados=%llu huella=%016llx desde_resuelto=%llu comandos_comparados=%llu\n",
   (unsigned long long)plans.load(),(unsigned long long)plans_ok.load(),(unsigned long long)plan_sum.load(),
   (unsigned long long)from_resolved.load(),(unsigned long long)lowered_checked.load());
  if(frames.load()||unread.load()) std::fprintf(stderr,"resolved-shadow: cuadros=%llu aceptados=%llu no_resueltos=%llu no_validos=%llu sin_lector=%llu operaciones=%llu glifos=%llu bytes=%llu\n",
   (unsigned long long)frames.load(),(unsigned long long)accepted.load(),(unsigned long long)unresolved.load(),(unsigned long long)invalid.load(),
   (unsigned long long)unread.load(),(unsigned long long)operations.load(),(unsigned long long)glyphs.load(),(unsigned long long)bytes.load());
 }
};
inline Totals& totals() noexcept { static Totals t; return t; }
template<class Store,class Frame> void check(Store& store,const Frame& frame,const Result& result) noexcept {
 auto& t=totals();
 try {
  Viewport v;
  if(store.current_viewport(v)!=FrameStatus::ok||!v.width||!v.height) return;
  if constexpr(!std::is_same_v<Frame,preparation::PreparedFrame>) { (void)frame;(void)result;++t.unread;return; }
  else {
   ++t.frames;
   const bool ok=result.status==Status::ok;
   if(ok) ++t.accepted;
   const auto resolved=resolved::resolve(frame,std::uint32_t(v.width),std::uint32_t(v.height),double(v.dpi));
   if(const auto* failure=std::get_if<resolved::ResolveFailure>(&resolved)) {
    ++t.unresolved;
    if(ok) { std::fprintf(stderr,"resolved-shadow: el nucleo acepta un cuadro que no se resuelve (codigo %d, evento %zu)\n",int(failure->code),failure->source); std::abort(); }
    return;
   }
   const auto& f=std::get<resolved::Frame>(resolved);
   if(const auto issue=resolved::validate(f)) {
    ++t.invalid;
    if(ok) { std::fprintf(stderr,"resolved-shadow: cuadro aceptado que no valida (codigo %d en %s[%zu])\n",int(issue->code),issue->table,issue->index); std::abort(); }
    return;
   }
   if(ok) { t.operations+=f.operations.size(); t.glyphs+=f.glyphs.size(); t.bytes+=resolved::byte_size(f); }
  }
 } catch(...) {}
}

namespace detail {
namespace prep = aether::rendering::preparation;
// Igualdad bit a bit de un agregado de floats; dos NaN cuentan como iguales.
template<class T> bool same_floats(const T& a,const T& b) noexcept {
 static_assert(sizeof(T)%sizeof(float)==0);
 float x[sizeof(T)/sizeof(float)],y[sizeof(T)/sizeof(float)];
 std::memcpy(x,&a,sizeof(T));std::memcpy(y,&b,sizeof(T));
 for(std::size_t i=0;i<sizeof(T)/sizeof(float);++i)
  if(std::memcmp(&x[i],&y[i],sizeof(float))!=0&&!(std::isnan(x[i])&&std::isnan(y[i]))) return false;
 return true;
}
// Compara lo que el nucleo lee de cada comando.
inline bool same_command(const prep::Command& a,const prep::Command& b) noexcept {
 if(&a==&b) return true;
 if(a.index()!=b.index()) return false;
 if(const auto* x=std::get_if<prep::Fill>(&a)) { const auto& y=std::get<prep::Fill>(b); return same_floats(x->rect,y.rect)&&same_floats(x->radii,y.radii)&&same_floats(x->color,y.color); }
 if(const auto* x=std::get_if<prep::Stroke>(&a)) { const auto& y=std::get<prep::Stroke>(b); return same_floats(x->rect,y.rect)&&same_floats(x->radii,y.radii)&&same_floats(x->stroke_width,y.stroke_width)&&same_floats(x->color,y.color); }
 if(const auto* x=std::get_if<prep::LinearGradientFill>(&a)) {
  const auto& y=std::get<prep::LinearGradientFill>(b);
  if(!same_floats(x->rect,y.rect)||!same_floats(x->gradient_rect,y.gradient_rect)||!same_floats(x->radii,y.radii)||!same_floats(x->direction_x,y.direction_x)||
     !same_floats(x->direction_y,y.direction_y)||!same_floats(x->opacity,y.opacity)||x->stops.size()!=y.stops.size()) return false;
  for(std::size_t i=0;i<x->stops.size();++i) if(!same_floats(x->stops[i].offset,y.stops[i].offset)||!same_floats(x->stops[i].color,y.stops[i].color)) return false;
  return true;
 }
 if(const auto* x=std::get_if<prep::BorderGroup>(&a)) {
  const auto& y=std::get<prep::BorderGroup>(b);
  if(!same_floats(x->outer,y.outer)||!same_floats(x->inner,y.inner)||!same_floats(x->outer_radii,y.outer_radii)||!same_floats(x->inner_radii,y.inner_radii)) return false;
  for(std::size_t s=0;s<4;++s) {
   if(x->sides[s].present!=y.sides[s].present) return false;
   if(x->sides[s].present&&(x->sides[s].style!=y.sides[s].style||!same_floats(x->sides[s].color,y.sides[s].color))) return false;
  }
  return true;
 }
 if(const auto* x=std::get_if<prep::BoxShadow>(&a)) {
  const auto& y=std::get<prep::BoxShadow>(b);
  return same_floats(x->rect,y.rect)&&same_floats(x->radii,y.radii)&&same_floats(x->shadow.offset_x,y.shadow.offset_x)&&same_floats(x->shadow.offset_y,y.shadow.offset_y)&&
   same_floats(x->shadow.blur_radius,y.shadow.blur_radius)&&same_floats(x->shadow.spread_radius,y.shadow.spread_radius)&&same_floats(x->shadow.color,y.shadow.color)&&
   (x->shadow.inset!=0)==(y.shadow.inset!=0);
 }
 if(const auto* x=std::get_if<prep::Image>(&a)) { const auto& y=std::get<prep::Image>(b); return same_floats(x->destination,y.destination)&&same_floats(x->source,y.source)&&same_floats(x->opacity,y.opacity)&&x->image==y.image&&x->affine==y.affine; }
 if(const auto* x=std::get_if<prep::PushClip>(&a)) { const auto& y=std::get<prep::PushClip>(b); return same_floats(x->rect,y.rect)&&same_floats(x->radii,y.radii); }
 if(const auto* x=std::get_if<prep::PushTransform>(&a)) return same_floats(x->matrix,std::get<prep::PushTransform>(b).matrix);
 if(const auto* x=std::get_if<prep::BeginOpacity>(&a)) return same_floats(x->opacity,std::get<prep::BeginOpacity>(b).opacity);
 if(const auto* x=std::get_if<prep::PushScroll>(&a)) { const auto& y=std::get<prep::PushScroll>(b); return std::memcmp(&x->x,&y.x,sizeof(double))==0&&std::memcmp(&x->y,&y.y,sizeof(double))==0; }
 if(const auto* x=std::get_if<prep::BackdropFilter>(&a)) {
  const auto& y=std::get<prep::BackdropFilter>(b);
  if(!same_floats(x->rect,y.rect)||!same_floats(x->radii,y.radii)||x->steps.size()!=y.steps.size()) return false;
  for(std::size_t i=0;i<x->steps.size();++i) if(x->steps[i].kind!=y.steps[i].kind||!same_floats(x->steps[i].amount,y.steps[i].amount)) return false;
  return true;
 }
 if(std::holds_alternative<prep::EndOpacity>(a)) return true;
 return false; // el texto solo vale por identidad
}
inline bool scope_end(const prep::Command& c) noexcept {
 return std::holds_alternative<prep::PopClip>(c)||std::holds_alternative<prep::PopTransform>(c)||std::holds_alternative<prep::PopScroll>(c);
}
struct Hash {
 std::uint64_t h{1469598103934665603ull};
 void bytes(const void* p,std::size_t n) noexcept { const auto* b=static_cast<const unsigned char*>(p); for(std::size_t i=0;i<n;++i) { h^=b[i]; h*=1099511628211ull; } }
 template<class T> void pod(const T& v) noexcept { bytes(&v,sizeof v); }
 void u(std::uint64_t v) noexcept { pod(v); }
};
}
// Con el lector activo: cada evento que el nucleo lee tiene su comando
// rehecho, en el mismo orden, con el mismo scroll y con los mismos valores.
inline void check_lowered(const preparation::PreparedFrame& frame,const resolved_plan::Lowered& lowered) noexcept {
 using namespace detail;
 const auto& events=frame.events();
 const auto& low=lowered.events;
 const auto fail=[](const char* what,std::size_t i){ std::fprintf(stderr,"resolved-shadow: el lector del cuadro resuelto no coincide con el evento %zu (%s)\n",i,what); std::abort(); };
 std::size_t j=0,compared=0;
 for(std::size_t i=0;i<events.size();++i) {
  const auto& c=events[i].command;
  if(scope_end(c)||std::holds_alternative<prep::BeginChunk>(c)||std::holds_alternative<prep::EndChunk>(c)) continue;
  while(j<low.size()&&scope_end(low[j].command)) ++j;
  if(j==low.size()) fail("falta",i);
  const auto& e=low[j++];
  if(e.index!=i) fail("orden",i);
  if(std::memcmp(&e.scroll_x,&events[i].scroll_x,sizeof(double))!=0||std::memcmp(&e.scroll_y,&events[i].scroll_y,sizeof(double))!=0||e.scroll_depth!=events[i].scroll_depth) fail("scroll",i);
  if(!same_command(e.command,c)) fail("valores",i);
  ++compared;
 }
 while(j<low.size()&&scope_end(low[j].command)) ++j;
 if(j!=low.size()) fail("sobra",events.size());
 totals().lowered_checked+=compared;
}
// Huella del plan de un cuadro. Solo para el tipo comun de cuadro preparado.
template<class Frame,class Plan> void note_plan(const Frame&,const Plan& plan,const Result& planned,std::size_t index,std::uint64_t work,bool from_resolved) noexcept {
 if constexpr(std::is_same_v<Frame,preparation::PreparedFrame>) {
  using namespace detail;
  auto& t=totals();
  Hash h;
  h.u(std::uint64_t(planned.status));
  if(planned.status!=Status::ok) { h.u(planned.command_index);h.u(planned.pixel_budget); }
  else {
   ++t.plans_ok;
   h.u(index);h.u(work);h.u(plan.max_layer_depth);h.u(plan.surface_bytes);h.u(plan.mask_bytes);h.u(plan.glyph_uses);h.u(plan.mask_pixels);
   h.u(plan.image_bytes);h.u(plan.image_uses);h.u(plan.corner_pixels);h.u(plan.inner_corner_pixels);h.u(plan.clip_corner_pixels);h.u(plan.draws.size());
   for(const auto& d:plan.draws) {
    h.pod(d.rect);h.pod(d.inner);h.pod(d.color);h.u(d.index);h.pod(d.original);h.pod(d.radius);h.pod(d.inner_original);h.pod(d.inner_radius);
    for(const auto* k=&d.clip;k;k=k->outer){h.pod(k->original);h.pod(k->radius);h.u(k->elliptic?1:0);if(k->elliptic)h.pod(k->corners);h.u(k->outer?1:0);}h.u(d.elliptic?1:0);if(d.elliptic)h.pod(d.corners);h.u(d.inner_elliptic?1:0);if(d.inner_elliptic)h.pod(d.inner_corners);h.u(d.shadow?1:0);h.pod(d.source);h.pod(d.excluded);h.pod(d.sigma);
    h.u(std::uint64_t(std::int64_t(d.layer_event)));h.pod(d.layer_opacity);h.pod(d.displacement_x);h.pod(d.displacement_y);h.pod(d.gradient_rect);h.pod(d.image_src);
    h.u(d.border?1:0);
    if(d.border) {
     h.pod(d.border->outer);h.pod(d.border->inner);h.pod(d.border->outer_radii);h.pod(d.border->inner_radii);
     for(const auto& side:d.border->sides) { h.u(side.present?1:0); if(side.present) { h.u(std::uint64_t(std::int64_t(side.style)));h.pod(side.color); } }
    }
    h.u(d.gradient?1:0);
    if(d.gradient) {
     h.pod(d.gradient->rect);h.pod(d.gradient->gradient_rect);h.pod(d.gradient->radii);h.pod(d.gradient->direction_x);h.pod(d.gradient->direction_y);h.pod(d.gradient->opacity);
     h.u(d.gradient->stops.size());
     for(const auto& stop:d.gradient->stops) { h.pod(stop.offset);h.pod(stop.color); }
    }
    h.u(d.image?1:0);
    if(d.image) {
     h.pod(d.image->destination);h.pod(d.image->source);h.pod(d.image->opacity);
     if(d.image->image) { h.u(std::uint64_t(d.image->image->width));h.u(std::uint64_t(d.image->image->height));h.u(d.image->image->pixels.size()); }
    }
    h.u(d.mask?1:0);
    if(d.mask) { h.u(d.mask->glyph_id);h.u(d.mask->flags);h.u(d.mask->phase_x);h.u(d.mask->phase_y);h.u(d.mask->bytes.size()); }
   }
  }
  ++t.plans;t.plan_sum+=h.h;
  if(from_resolved) ++t.from_resolved;
 } else { (void)plan;(void)planned;(void)index;(void)work;(void)from_resolved; }
}
}
