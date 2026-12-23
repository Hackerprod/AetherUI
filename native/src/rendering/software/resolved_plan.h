#pragma once
// Lector del cuadro resuelto para el backend de CPU (T1.2, paso 3).
//
// Con la opcion de CMake AETHER_RESOLVED_PLAN (apagada por defecto) la primera
// pasada del nucleo deja de recorrer los eventos del PreparedFrame: el cuadro
// se resuelve, y este lector recorre el cuadro resuelto en el orden original
// (`source`) y entrega a la pasada de admision la geometria, las pinturas, los
// recortes, las transformaciones, el scroll, las capas y las imagenes leidas
// de sus tablas.
//
// Es un puente, no el final: la pasada de admision sigue hablando con los
// tipos de comando de la preparacion, asi que el lector los rehace a partir de
// las tablas. La conversion es exacta (float -> double -> float), y por eso el
// plan, el trabajo cobrado y los pixeles son los mismos que por la via de
// eventos. Lo que todavia no sale de las tablas:
//  - el texto: cada tirada de glifos se enlaza por `Operation::source` con el
//    texto preparado, que lleva la tirada conformada y la clave de sus
//    mascaras, hasta que exista la cache de glifos (T1.6);
//  - el contenido de las imagenes llega por resolved::Bindings.
// La memoria de estas tablas no pasa por la contabilidad del almacen.
//
// Si el cuadro no se puede resolver o leer, quien llama vuelve a la via de
// eventos, que es la que da el diagnostico.
#include "../resolved/resolve.h"
#include <cstddef>
#include <vector>
namespace aether::rendering::software::resolved_plan {
namespace prep = aether::rendering::preparation;

// Lo mismo que la pasada de admision lee de un PreparedEvent, mas el indice
// del evento original.
struct Event {
 const prep::Command& command;
 double scroll_x, scroll_y;
 std::size_t scroll_depth;
 std::size_t index;
 Event(const prep::Command& c,double x,double y,std::size_t depth,std::size_t i) noexcept:command(c),scroll_x(x),scroll_y(y),scroll_depth(depth),index(i){}
};
// El indice del comando lo da el evento, no la posicion en la lista.
inline void sync_index(const Event& event,std::size_t& index) noexcept { index=event.index; }

struct Lowered {
 resolved::Frame frame;
 resolved::Bindings bindings;
 std::vector<prep::Command> owned; // comandos rehechos; `events` los referencia
 std::vector<Event> events;
};

namespace detail {
inline prep::Rect rect(const resolved::Rect& r) noexcept { return {float(r.x),float(r.y),float(r.width),float(r.height)}; }
inline prep::Radii radii(const resolved::Radii& r) noexcept {
 prep::Radii o{};
 o.top_left_x=float(r.top_left.x);o.top_left_y=float(r.top_left.y);o.top_right_x=float(r.top_right.x);o.top_right_y=float(r.top_right.y);
 o.bottom_right_x=float(r.bottom_right.x);o.bottom_right_y=float(r.bottom_right.y);o.bottom_left_x=float(r.bottom_left.x);o.bottom_left_y=float(r.bottom_left.y);
 return o;
}
inline prep::Color color(const resolved::Color& c) noexcept { prep::Color o{};o.r=c.r;o.g=c.g;o.b=c.b;o.a=c.a;return o; }
inline prep::Matrix matrix(const resolved::Matrix& m) noexcept {
 prep::Matrix o{};o.m11=float(m.m11);o.m12=float(m.m12);o.m21=float(m.m21);o.m22=float(m.m22);o.dx=float(m.dx);o.dy=float(m.dy);return o;
}
struct Scroll { double x{},y{}; std::size_t depth{}; };
}

// Rehace, desde el cuadro resuelto de `out`, la secuencia que lee la pasada
// de admision. `prepared` solo se consulta para enlazar el texto.
inline bool lower(const preparation::PreparedFrame& prepared,Lowered& out) {
 using namespace detail;
 namespace r = aether::rendering::resolved;
 const auto& f=out.frame;
 const auto& source_events=prepared.events();
 if(f.transforms.empty()||out.bindings.images.size()!=f.images.size()) return false;
 static const prep::Command pop_transform{prep::PopTransform{}},pop_scroll{prep::PopScroll{}},pop_clip{prep::PopClip{}};

 // Scroll acumulado de cada nodo, con la misma resta y en el mismo orden que
 // la preparacion.
 std::vector<Scroll> scroll(f.transforms.size());
 for(std::size_t i=1;i<f.transforms.size();++i) {
  const auto& n=f.transforms[i];
  if(n.parent>=i) return false;
  scroll[i]=scroll[n.parent];
  if(n.scroll!=r::none) {
   if(n.scroll>=f.scrolls.size()) return false;
   scroll[i].x-=f.scrolls[n.scroll].x;scroll[i].y-=f.scrolls[n.scroll].y;++scroll[i].depth;
  }
 }

 out.owned.clear();out.events.clear();
 out.owned.reserve(f.transforms.size()+f.clips.size()+f.operations.size()); // sin realojar: `events` guarda referencias
 out.events.reserve(2*(f.transforms.size()+f.clips.size())+f.operations.size());
 r::Index transform=0,clip=r::none;
 const auto push=[&](const prep::Command& c,std::size_t index){ out.events.emplace_back(c,scroll[transform].x,scroll[transform].y,scroll[transform].depth,index); };
 const auto own=[&](prep::Command&& c,std::size_t index){ out.owned.push_back(std::move(c));push(out.owned.back(),index); };
 // Cierra ambitos hasta dejar abierto el que la entrada necesita. Un nodo ya
 // cerrado no se vuelve a abrir: si hiciera falta, el cuadro no es de fiar.
 const auto to_transform=[&](r::Index target,std::size_t index) {
  while(transform!=target) {
   if(transform==0) return false;
   const bool scrolled=f.transforms[transform].scroll!=r::none;
   transform=f.transforms[transform].parent;
   push(scrolled?pop_scroll:pop_transform,index);
  }
  return true;
 };
 const auto to_clip=[&](r::Index target,std::size_t index) {
  while(clip!=target) {
   if(clip==r::none) return false;
   clip=f.clips[clip].parent;
   push(pop_clip,index);
  }
  return true;
 };

 std::size_t t=1,c=0,o=0;
 const auto inf=std::size_t(-1);
 for(;;) {
  const std::size_t ts=t<f.transforms.size()?f.transforms[t].source:inf;
  const std::size_t cs=c<f.clips.size()?f.clips[c].source:inf;
  const std::size_t os=o<f.operations.size()?f.operations[o].source:inf;
  if(ts==inf&&cs==inf&&os==inf) break;
  if(ts<=cs&&ts<=os) {
   const auto& n=f.transforms[t];
   if(!to_transform(n.parent,ts)) return false;
   transform=r::Index(t);
   if(n.scroll!=r::none) {
    prep::PushScroll p;p.id=f.scrolls[n.scroll].id;p.x=f.scrolls[n.scroll].x;p.y=f.scrolls[n.scroll].y;own(prep::Command{p},ts);
   } else own(prep::Command{prep::PushTransform{matrix(n.local)}},ts);
   ++t;
  } else if(cs<=os) {
   const auto& n=f.clips[c];
   if(n.transform>=f.transforms.size()||!to_transform(n.transform,cs)||!to_clip(n.parent,cs)) return false;
   clip=r::Index(c);
   own(prep::Command{prep::PushClip{rect(n.rect),radii(n.radii)}},cs);
   ++c;
  } else {
   const auto& op=f.operations[o];
   if(op.transform>=f.transforms.size()||!to_transform(op.transform,os)||!to_clip(op.clip,os)) return false;
   switch(op.kind) {
    case r::OperationKind::fill: {
     if(op.payload>=f.fills.size()) return false;
     const auto& v=f.fills[op.payload];
     if(v.paint.kind==r::PaintKind::solid) own(prep::Command{prep::Fill{rect(v.rect),radii(v.radii),color(v.paint.color)}},os);
     else {
      if(v.paint.gradient>=f.gradients.size()) return false;
      const auto& g=f.gradients[v.paint.gradient];
      if(g.first_stop>f.stops.size()||g.stop_count>f.stops.size()-g.first_stop) return false;
      prep::LinearGradientFill p;p.rect=rect(v.rect);p.gradient_rect=rect(g.box);p.radii=radii(v.radii);
      p.direction_x=float(g.direction_x);p.direction_y=float(g.direction_y);p.opacity=op.opacity;
      p.stops.reserve(g.stop_count);
      for(std::uint32_t k=0;k<g.stop_count;++k) p.stops.push_back({f.stops[g.first_stop+k].offset,color(f.stops[g.first_stop+k].color)});
      own(prep::Command{std::move(p)},os);
     }
     break;
    }
    case r::OperationKind::stroke: {
     if(op.payload>=f.strokes.size()) return false;
     const auto& v=f.strokes[op.payload];
     if(v.paint.kind!=r::PaintKind::solid) return false;
     own(prep::Command{prep::Stroke{rect(v.rect),radii(v.radii),float(v.width),color(v.paint.color)}},os);
     break;
    }
    case r::OperationKind::borders: {
     if(op.payload>=f.borders.size()) return false;
     const auto& v=f.borders[op.payload];
     prep::BorderGroup p;p.outer=rect(v.outer);p.inner=rect(v.inner);p.outer_radii=radii(v.outer_radii);p.inner_radii=radii(v.inner_radii);
     for(std::size_t s=0;s<4;++s) if(v.sides[s].style!=r::BorderStyle::none) p.sides[s]={true,int(v.sides[s].style),color(v.sides[s].color)};
     own(prep::Command{p},os);
     break;
    }
    case r::OperationKind::box_shadow: {
     if(op.payload>=f.shadows.size()) return false;
     const auto& v=f.shadows[op.payload];
     prep::BoxShadow p;p.rect=rect(v.rect);p.radii=radii(v.radii);
     p.shadow.offset_x=float(v.offset_x);p.shadow.offset_y=float(v.offset_y);p.shadow.blur_radius=float(v.blur_radius);
     p.shadow.spread_radius=float(v.spread);p.shadow.color=color(v.color);p.shadow.inset=v.inset?1:0;
     own(prep::Command{p},os);
     break;
    }
    case r::OperationKind::image: {
     if(op.payload>=f.image_draws.size()) return false;
     const auto& v=f.image_draws[op.payload];
     if(v.image>=out.bindings.images.size()) return false;
     if(v.affine) return false;  // T6.10: solo la GPU remuestrea la capa
     prep::Image p;p.destination=rect(v.destination);p.source=rect(v.source);p.opacity=op.opacity;p.image=out.bindings.images[v.image];
     own(prep::Command{std::move(p)},os);
     break;
    }
    case r::OperationKind::glyphs: {
     // Enlace transitorio con el texto preparado (ver cabecera).
     if(os>=source_events.size()) return false;
     const auto& command=source_events[os].command;
     if(!std::holds_alternative<prep::Text>(command)&&!std::holds_alternative<prep::TextShadow>(command)) return false;
     push(command,os);
     break;
    }
    case r::OperationKind::begin_layer: {
     if(op.payload>=f.layers.size()) return false;
     prep::BeginOpacity p;p.id=f.layers[op.payload].id;p.opacity=op.opacity;own(prep::Command{p},os);
     break;
    }
    case r::OperationKind::end_layer: own(prep::Command{prep::EndOpacity{}},os);break;
    case r::OperationKind::backdrop_filter: {
     if(op.payload>=f.backdrops.size()) return false;
     const auto& v=f.backdrops[op.payload];
     if(v.first_step>f.filter_steps.size()||v.step_count>f.filter_steps.size()-v.first_step) return false;
     prep::BackdropFilter p;p.rect=rect(v.rect);p.radii=radii(v.radii);
     for(std::uint32_t k=0;k<v.step_count;++k) p.steps.push_back({std::int32_t(f.filter_steps[v.first_step+k].kind),float(f.filter_steps[v.first_step+k].amount)});
     own(prep::Command{std::move(p)},os);
     break;
    }
    default: return false;
   }
   ++o;
  }
 }
 return true;
}

// Resuelve el cuadro preparado y lo deja listo para la pasada de admision.
inline bool build(const preparation::PreparedFrame& prepared,std::uint32_t width,std::uint32_t height,double device_scale,Lowered& out) {
 out.bindings.images.clear();
 auto resolved=resolved::resolve(prepared,width,height,device_scale,&out.bindings);
 auto* frame=std::get_if<resolved::Frame>(&resolved);
 if(!frame) return false;
 out.frame=std::move(*frame);
 return lower(prepared,out);
}
}
