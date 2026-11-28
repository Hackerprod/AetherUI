#include "paint_finalize.h"
#include "raster_coordinate.h"
#include "session.h"
#include "../display_list_types.h"
#include <cstring>
#include <set>
#include <tuple>

namespace aether::rendering::html_ltr {
namespace {
[[noreturn]] void internal() { throw Error{AETHER_ERROR_INTERNAL}; }
[[noreturn]] void unsupported() { throw Error{AETHER_ERROR_UNSUPPORTED}; }
void reserve_items(FontProvider& provider,std::size_t n,std::size_t size) {
 if (size && n > FontProvider::payload_limit / size) throw Error{AETHER_ERROR_LIMIT_EXCEEDED};
 provider.reserve_payload(n*size);
}
bool same(aether_rectf a,aether_rectf b) {
 return a.x==b.x&&a.y==b.y&&a.width==b.width&&a.height==b.height;
}
bool same(aether_text_metrics_t a,aether_text_metrics_t b) {
 return a.width==b.width&&a.height==b.height&&a.baseline==b.baseline;
}
bool same(const text::Glyph& a,const text::Glyph& b) {
 return a.id==b.id&&a.cluster==b.cluster&&a.advance_x==b.advance_x&&a.advance_y==b.advance_y&&a.offset_x==b.offset_x&&a.offset_y==b.offset_y;
}
void rect(aether_rectf r) {
 // Generated NaN evidence is INTERNAL; legitimate accumulated overflow is a limit.
 absolute_coordinate(r.x);absolute_coordinate(r.y);
 logical_extent(r.width);logical_extent(r.height);
 absolute_coordinate(double(r.x)+r.width);absolute_coordinate(double(r.y)+r.height);
}
void square(aether_corner_radii r) {
 if(r.top_left_x!=0||r.top_left_y!=0||r.top_right_x!=0||r.top_right_y!=0||
    r.bottom_right_x!=0||r.bottom_right_y!=0||r.bottom_left_x!=0||r.bottom_left_y!=0) unsupported();
}
// Source authorization is independent of the text/control profile. Clips remain
// square, and historical profiles retain their exact previous admission.
float box_radius(aether_rectf box,aether_corner_radii r,BoxPaintPolicy policy) {
 if(policy==BoxPaintPolicy::square_only){square(r);return 0;}
 if(policy!=BoxPaintPolicy::source_rounded)internal();
 const float radius=r.top_left_x;
 for(float value:{r.top_left_x,r.top_left_y,r.top_right_x,r.top_right_y,
                  r.bottom_right_x,r.bottom_right_y,r.bottom_left_x,r.bottom_left_y}){
  if(!std::isfinite(value))internal();
  if(value<0||value!=radius||value>32)unsupported();
 }
 if(radius>0&&(box.width<=0||box.height<=0||2*double(radius)>std::min(box.width,box.height)))unsupported();
 return radius;
}
void opaque(aether_color_rgba c) {
 if(!std::isfinite(c.r)||!std::isfinite(c.g)||!std::isfinite(c.b)||!std::isfinite(c.a))internal();
 if(c.r<0||c.r>1||c.g<0||c.g>1||c.b<0||c.b>1||c.a!=1)unsupported();
}
void product_matches(const FinalText& final,const text::ShapedRun* key) {
 if(!final.original||final.original.get()!=key||!final.product||!final.product->binding)internal();
 const auto& run=*final.original;const auto& product=*final.product;
 if(run.paragraph||run.font!=product.binding->font()||run.source!=product.source||
    !same(run.metrics,product.metrics)||run.glyphs.size()!=product.glyphs.size()||
    product.prefixes.size()!=product.glyphs.size()+1||product.prefixes.front()!=0)internal();
 validate_run_transport(run.source,run.glyphs,run.metrics.width,run.metrics.height,run.metrics.baseline);
 rect(final.rect);
 if(final.rect.width!=run.metrics.width||final.rect.height!=run.metrics.height)internal();
 const double scale=double(run.font->size_26_6)/64/product.binding->face()->units_per_em();
 if(float(scaled_design_prefix(product.prefixes.back(),scale))!=product.metrics.width)internal();
 for(std::size_t i=0;i<run.glyphs.size();++i) {
  if(!same(run.glyphs[i],product.glyphs[i])||run.glyphs[i].advance_y||run.glyphs[i].offset_x||run.glyphs[i].offset_y||
     product.prefixes[i+1]<product.prefixes[i])internal();
  const double advance=scaled_design_prefix(product.prefixes[i+1]-product.prefixes[i],scale);
  if(run.glyphs[i].advance_x!=quantize_absolute(advance))internal();
 }
}
void validate_controls(const NativePaintList& native,FontProvider& provider,BoxPaintPolicy policy) {
 const auto* list=NativeListAccess::list(native);if(!list)internal();
 // Ciclo 18 (Cambio 5): offsets de scroll admitidos. build_scroll ya
 // garantiza 0<=offset<=rango y representabilidad float exacta
 // (display_list_builder.cpp:1407-1413); la fase de mascara sigue el
 // scroll en el segundo bucle (Cambio 6, prepare_masks :311-331), asi
 // que ya no hay perdida silenciosa de mascara. Aqui solo se exige que
 // cada PUSH_SCROLL_OFFSET tenga su estado (existencia, como
 // copy_command en aether_command_source.cpp:130-135 (PUSH) y :139-144
 // (chrome)).
 if(!list->border_groups.empty())unsupported(); // nonuniform emitter, outside profile
 if(list->native_gradient_unproven)unsupported(); // Ciclo 03 (Cambio 7): los gradientes probados
 // ya no se rechazan aquí; solo el flag unproven sigue siendo un rechazo.
 reserve_items(provider,list->commands.size(),sizeof(std::pair<int,std::int64_t>));
 reserve_items(provider,list->commands.size(),sizeof(std::pair<double,double>)); // Ciclo 05 (Cambio 3, m12): la pila transform_stack, como máximo una entrada por PUSH_TRANSFORM.
 std::vector<std::pair<int,std::int64_t>> controls;
 double transform_acc_x=0,transform_acc_y=0; // Ciclo 05 (Cambio 3): acumulado de traslaciones, espejo de la pila transforms del kernel (render_kernel.h:211-212).
 std::vector<std::pair<double,double>> transform_stack;
 const auto& focus=native.interaction_focus;
 if(focus.owner){if(focus.owner!=focus.requested||focus.command_index>=list->commands.size()||list->commands[focus.command_index].tag!=AETHER_PAINT_STROKE_ROUNDED_RECT)internal();rect(focus.border);if(focus.border.width<=0||focus.border.height<=0)internal();}
 else if(focus.command_index!=SIZE_MAX)internal();
 std::size_t command_index=0;
 for(const auto& command:list->commands) {
  const bool focus_command=focus.owner&&command_index==focus.command_index;
  ++command_index;
  switch(command.tag) {
  case AETHER_PAINT_FILL_ROUNDED_RECT:
   rect(command.data.fill_rounded_rect.rect);box_radius(command.data.fill_rounded_rect.rect,command.data.fill_rounded_rect.radii,policy);opaque(command.data.fill_rounded_rect.color);break;
  case AETHER_PAINT_STROKE_ROUNDED_RECT: {
   const auto& s=command.data.stroke_rounded_rect;rect(s.rect);
   if(focus_command){
    const aether_rectf expected{focus.border.x-2,focus.border.y-2,focus.border.width+4,focus.border.height+4};
    if(!same(s.rect,expected)||s.stroke_width!=1||s.color.r!=0.145f||s.color.g!=0.388f||s.color.b!=0.922f||s.color.a!=0.75f)internal();
    const auto& r=s.radii;
    if(r.top_left_x!=2||r.top_left_y!=2||r.top_right_x!=2||r.top_right_y!=2||r.bottom_left_x!=2||r.bottom_left_y!=2||r.bottom_right_x!=2||r.bottom_right_y!=2)internal();
   }else{
    const float radius=box_radius(s.rect,s.radii,policy);opaque(s.color);
    if(!std::isfinite(s.stroke_width))internal();
    // Stroke rect/radius describe the centre line. Recover the outer radius
    // without rounding subpixel normalized geometry. b<=R keeps it nonzero.
    if(radius>0&&(s.stroke_width<=0||s.stroke_width>8||s.stroke_width>double(radius)+double(s.stroke_width)/2||double(radius)+double(s.stroke_width)/2>32))unsupported();
   }
   if(!std::isfinite(s.stroke_width))internal();
   if(s.stroke_width<0||s.stroke_width>128)unsupported();
   break;
  }
  case AETHER_PAINT_DRAW_TEXT:break; // complete identity check below
  case AETHER_PAINT_PUSH_CLIP:
   rect(command.data.push_clip.rect);square(command.data.push_clip.radii);controls.emplace_back(AETHER_PAINT_PUSH_CLIP,0);break;
  case AETHER_PAINT_POP_CLIP:
   if(controls.empty()||controls.back().first!=AETHER_PAINT_PUSH_CLIP)internal();
   controls.pop_back();break;
  case AETHER_PAINT_PUSH_SCROLL_OFFSET: {
   // Ciclo 14 (Cambio 6): espejo de PUSH_CLIP (:111-112) + la
   // comprobacion de existencia que hace copy_command
   // (aether_command_source.cpp:130-144: lookup por id, INVALID_PAYLOAD
   // si falta). Ciclo 18 (Cambio 5): el offset ya no se re-chequea
   // aqui (los offsets no cero son admitidos; build_scroll garantiza
   // 0<=offset<=rango y la fase de mascara sigue el scroll en el
   // segundo bucle).
   const auto& p=command.data.push_scroll_offset;
   bool found=false;
   for(const auto& s:native.scroll)if(s.id==p.scroll_container_id)found=true;
   if(!found)unsupported();
   controls.emplace_back(AETHER_PAINT_PUSH_SCROLL_OFFSET,0);break;
  }
  case AETHER_PAINT_POP_SCROLL_OFFSET:
   if(controls.empty()||controls.back().first!=AETHER_PAINT_PUSH_SCROLL_OFFSET)internal();
   controls.pop_back();break;
  case AETHER_PAINT_DRAW_SCROLLBAR_CHROME: {
   // Ciclo 14 (Cambio 6): el chrome solo es valido si su contenedor
   // existe en native.scroll (misma lookup que copy_command). No
   // toca `controls`: el chrome no abre ni cierra ambito.
   const auto& c=command.data.draw_scrollbar_chrome;
   bool found=false;
   for(const auto& s:native.scroll)if(s.id==c.scroll_container_id)found=true;
   if(!found)unsupported();
   break;
  }
  case AETHER_PAINT_PUSH_TRANSFORM: {
   // Ciclo 05 (Cambio 3): espejo del kernel (render_kernel.h:135-136,233-242).
   // El snapshot solo comprueba finitud (paint_snapshot.cpp:131-132); los
   // topes los aplica el kernel en render, y este caso es el último guardián
   // antes. La pila espeja la del kernel (transforms, render_kernel.h:211,242):
   // el push guarda el acumulado previo y el pop lo restaura.
   const auto& m=command.data.push_transform.matrix;
   if(m.m11!=1||m.m12!=0||m.m21!=0||m.m22!=1)unsupported(); // translation()
   if(!std::isfinite(m.dx)||!std::isfinite(m.dy))unsupported();
   if(std::fabs(double(m.dx))>65536||std::fabs(double(m.dy))>65536)unsupported(); // bounded_offset
   const double acc_x=transform_acc_x+double(m.dx),acc_y=transform_acc_y+double(m.dy);
   if(std::fabs(acc_x)>65536||std::fabs(acc_y)>65536)unsupported(); // acumulado
   transform_stack.emplace_back(transform_acc_x,transform_acc_y);
   transform_acc_x=acc_x;transform_acc_y=acc_y;
   controls.emplace_back(AETHER_PAINT_PUSH_TRANSFORM,0);break;
  }
  case AETHER_PAINT_POP_TRANSFORM:
   if(controls.empty()||controls.back().first!=AETHER_PAINT_PUSH_TRANSFORM)internal();
   controls.pop_back();
   transform_acc_x=transform_stack.back().first;transform_acc_y=transform_stack.back().second;
   transform_stack.pop_back();break;
  case AETHER_PAINT_BEGIN_PAINT_CHUNK:
   if(command.data.paint_chunk.style_node_id<=0)internal();
   controls.emplace_back(AETHER_PAINT_BEGIN_PAINT_CHUNK,command.data.paint_chunk.style_node_id);break;
  case AETHER_PAINT_END_PAINT_CHUNK:
   if(controls.empty()||controls.back()!=std::pair<int,std::int64_t>{AETHER_PAINT_BEGIN_PAINT_CHUNK,command.data.paint_chunk.style_node_id})internal();
   controls.pop_back();break;
  case AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT: {
   // Ciclo 03 (Cambio 7): espejo de lo que el snapshot ya comprueba
   // (paint_snapshot.cpp, LinearGradientFill). La procedencia del puntero
   // de paradas no se duplica aquí: es trabajo del snapshot.
   const auto& g = command.data.fill_rounded_rect_gradient;
   rect(g.rect); box_radius(g.rect, g.radii, policy);
   rect(g.gradient_rect);
   if (g.gradient_rect.width <= 0 || g.gradient_rect.height <= 0) unsupported();
   const double norm = std::hypot(double(g.gradient.direction_x), double(g.gradient.direction_y));
   if (!std::isfinite(norm) || norm < .9999 || norm > 1.0001) unsupported();
   if (!g.gradient.stops || g.gradient.stop_count < 2 || g.gradient.stop_count > 64) unsupported();
   if (!std::isfinite(g.opacity) || g.opacity < 0 || g.opacity > 1) unsupported();
   float previous = 0;
   for (int32_t i = 0; i < g.gradient.stop_count; ++i) {
    const auto& stop = g.gradient.stops[i];
    if (!std::isfinite(stop.offset) || stop.offset < 0 || stop.offset > 1 || stop.offset < previous) unsupported();
    previous = stop.offset;
   }
   break;
  }
  case AETHER_PAINT_DRAW_BOX_SHADOW: {
   // Ciclo 04 (Cambio 3): espejo de lo que el snapshot ya comprueba
   // (paint_snapshot.cpp:107-111, ayudantes :16-29). La procedencia de
   // los topes del kernel (8192, blur 64, blur (0,1)) NO se duplica aquí:
   // los garantiza css() (§2.5) y los aplica el kernel en prepare.
   const auto& p = command.data.draw_box_shadow;
   rect(p.rect); box_radius(p.rect, p.radii, policy);
   const auto& c = p.shadow.color;
   if(!std::isfinite(c.r) || !std::isfinite(c.g) || !std::isfinite(c.b) ||
      !std::isfinite(c.a) || c.r < 0 || c.r > 1 || c.g < 0 || c.g > 1 ||
      c.b < 0 || c.b > 1 || c.a < 0 || c.a > 1) unsupported(); // snapshot :26-29
   // (opaque() no sirve: exige a == 1)
   if(!std::isfinite(p.shadow.offset_x) || !std::isfinite(p.shadow.offset_y)) unsupported();
   if(!std::isfinite(p.shadow.spread_radius)) unsupported();
   if(!std::isfinite(p.shadow.blur_radius) || p.shadow.blur_radius < 0) unsupported(); // :16
   if(p.shadow.inset != AETHER_FALSE && p.shadow.inset != AETHER_TRUE) unsupported();
   if(p.shadow.inset == AETHER_TRUE) unsupported();       // defensa en profundidad, §2.5
   break;
  }
  case AETHER_PAINT_DRAW_TEXT_SHADOW: {
   // Ciclo 13 (Cambio 6): espejo de lo que el snapshot ya comprueba
   // (paint_snapshot.cpp, TextShadow). La procedencia de los topes
   // del kernel (blur == 0, |offset| <= 8192, spread == 0) NO se
   // duplica aqui: los garantiza css()/subset (§2.5) y los aplica
   // el kernel en prepare.
   const auto& p = command.data.draw_text_shadow;
   rect(p.rect);
   const auto& c = p.shadow.color;
   if(!std::isfinite(c.r) || !std::isfinite(c.g) || !std::isfinite(c.b) ||
      !std::isfinite(c.a) || c.r < 0 || c.r > 1 || c.g < 0 || c.g > 1 ||
      c.b < 0 || c.b > 1 || c.a < 0 || c.a > 1) unsupported();
   if(!std::isfinite(p.shadow.offset_x) || !std::isfinite(p.shadow.offset_y)) unsupported();
   if(!std::isfinite(p.shadow.spread_radius)) unsupported();
   if(!std::isfinite(p.shadow.blur_radius) || p.shadow.blur_radius < 0) unsupported();
   if(p.shadow.inset != AETHER_FALSE && p.shadow.inset != AETHER_TRUE) unsupported();
   if(p.shadow.inset == AETHER_TRUE) unsupported();       // defensa en profundidad, §2.5
   if(!p.text) unsupported();
   break;
  }
  case AETHER_PAINT_DRAW_BACKGROUND_IMAGE: {
   const auto& d = command.data.draw_background_image;
   if (!d.has_resolved_geometry) break; // Sin resolver: NO rechazar aquí.
   // Snapshot lo rechaza con UNSUPPORTED_TAG (§2.2.4, regla 1) y §2.6.5 lo
   // mapea a PREPARATION (8) con command_index. Si este caso exigiera
   // has_resolved_geometry == TRUE (Rev 2), finalize_paint rechazaría antes
   // de snapshot — etapa TRANSPORT (7), sin índice — y B2/R9 fallarían.
   rect(d.paint_rect);
   if (!std::isfinite(d.opacity) || d.opacity < 0 || d.opacity > 1) unsupported();
   if (!d.source || !*d.source) unsupported();
   if (!std::isfinite(d.source_rect.x) || !std::isfinite(d.source_rect.y) ||
       !std::isfinite(d.source_rect.width) || !std::isfinite(d.source_rect.height) ||
       d.source_rect.width <= 0 || d.source_rect.height <= 0) unsupported();
   if (!std::isfinite(d.destination_rect.x) || !std::isfinite(d.destination_rect.y) ||
       !std::isfinite(d.destination_rect.width) || !std::isfinite(d.destination_rect.height) ||
       d.destination_rect.width <= 0 || d.destination_rect.height <= 0) unsupported();
   break;
  }
  default:unsupported();
  }
 }
 if(!controls.empty())internal();
 reserve_items(provider,native.events.size(),sizeof(std::uint64_t)*3);
 std::vector<std::uint64_t> stack;std::set<std::uint64_t> ids;
 std::size_t previous=0;
 for(const auto& e:native.events) {
  if(e.boundary<previous||e.boundary>list->commands.size()||!e.id)internal();
  previous=e.boundary;
  // Ciclo 07 (Cambio 3): eventos de opacidad admitidos en [0,1], espejo
  // exacto del snapshot (paint_snapshot.cpp:79-82: id no nulo,
  // 0<=opacity<=1). El resto del bucle (disciplina de pila, ids, padres,
  // limites) no cambia.
  if(!std::isfinite(e.opacity)||e.opacity<0||e.opacity>1)unsupported();
  if(e.open) {
   if(e.parent!=(stack.empty()?0:stack.back())||!ids.insert(e.id).second)internal();
   stack.push_back(e.id);
  } else {
   if(stack.empty()||stack.back()!=e.id)internal();
   stack.pop_back();
   if(e.parent!=(stack.empty()?0:stack.back()))internal();
  }
 }
 if(!stack.empty())internal();
}
struct MaskKey {
 const text::FontInstance* font;std::uint32_t glyph,flags;std::uint8_t x,y;
 bool operator<(const MaskKey& rhs)const noexcept {
  if(font!=rhs.font)return std::less<const text::FontInstance*>{}(font,rhs.font);
  return std::tie(glyph,flags,x,y)<std::tie(rhs.glyph,rhs.flags,rhs.x,rhs.y);
 }
};
// Private validation seam: also exercised with a deliberately altered phase in
// the focal TU. A raster result never supplies authority to change the key.
void validate_generated_mask(const std::shared_ptr<const text::GlyphMaskA8>& mask,
 const std::shared_ptr<const text::FontInstance>& font,const MaskKey& key) {
 if(!mask||mask->font!=font||mask->glyph_id!=key.glyph||mask->flags!=key.flags||mask->phase_x!=key.x||mask->phase_y!=key.y)internal();
}
// Ciclo 13 (Cambio 7): prepara las mascaras A8 de los glifos de
// `run` con el producto de fuente `product`. `origin_x` es el
// `final.rect.x` CRUDO del texto (sin redondear: el bucle lo usa
// tal cual en quantize_endpoint); `scale` es el de :330;
// `qy` es quantize_absolute(entry.placement.baseline) (:331);
// `dx_q`/`dy_q` son el desplazamiento acumulado en 1/64 px (:334-335);
// `phase_dx`/`phase_dy` son el desplazamiento de fase ADICIONAL en
// 1/64 px (0,0 para el texto; raster_phase(offset) para la sombra,
// §1 Q2). `glyphs` es la copia local del run: se muta aqui (solo
// `advance_x`) y el llamador la consume en :381-382 para
// reconstruir el run. `provider`/`mask_keys`/`masks` son los del
// bucle; las reservas (:336-338) viven aqui dentro, no en el llamador.
static void prepare_masks(
 const std::shared_ptr<const text::ShapedRun>& run,
 const FontProduct& product, double origin_x, double scale,
 std::int32_t qy, std::int32_t dx_q, std::int32_t dy_q,
 std::int32_t phase_dx, std::int32_t phase_dy,
 std::vector<text::Glyph>& glyphs,
 FontProvider& provider, std::set<MaskKey>& mask_keys,
 std::vector<std::shared_ptr<const text::GlyphMaskA8>>& masks) {
 reserve_items(provider,run->glyphs.size(),sizeof(text::Glyph));
 reserve_items(provider,run->source.size(),sizeof(char));
 provider.reserve_payload(sizeof(text::ShapedRun));
 for(std::size_t j=0;j<glyphs.size();++j) {
  const auto current=quantize_endpoint(origin_x,scaled_design_prefix(product.prefixes[j],scale));
  const auto next=quantize_endpoint(origin_x,scaled_design_prefix(product.prefixes[j+1],scale));
  glyphs[j].advance_x=endpoint_delta(current,next);
  // Ciclo 11: la fase es la del pen DESPLAZADO (kernel render_kernel.h:
  // 414-418), no la del pen de layout. La fase es aditiva mod 64 (ver
  // plan §2.1): raster_phase(a+b) = (raster_phase(a)+raster_phase(b))%64,
  // asi que la suma nunca sale del rango de checked_component aunque el
  // pen desplazado supere 65536 (el kernel rechaza ese caso en grid()
  // antes del lookup; guardia B-TT13). FORMA INGENUA PROHIBIDA:
  // raster_phase(current+dx_q) lanzaria LIMIT_EXCEEDED en B6.
  const std::uint8_t phase_x=static_cast<std::uint8_t>((raster_phase(current)+raster_phase(dx_q)+phase_dx)%64);
  const std::uint8_t phase_y=static_cast<std::uint8_t>((raster_phase(qy)+raster_phase(dy_q)+phase_dy)%64);
  const MaskKey key{run->font.get(),glyphs[j].id,run->font->raster_flags,phase_x,phase_y};
  if(!mask_keys.contains(key)) {
   if(mask_keys.empty()) HTML_LTR_STAGE(masks);
   reserve_items(provider,1,sizeof(MaskKey)+sizeof(std::shared_ptr<const text::GlyphMaskA8>)+sizeof(text::GlyphMaskA8));
   auto outline=provider.outline(product.binding,glyphs[j].id);
   // The raster routine debits mask bytes before allocation. Lend it the
   // smaller remaining allowance of BOTH budgets so A8 allocation cannot
   // temporarily bypass the aggregate session-payload quota. Its noexcept
   // return lets us record any debit even on OOM without a refund.
   const auto mask_remaining=provider.mask_budget.remaining;
   const auto payload_remaining=FontProvider::payload_limit-provider.usage().payload;
   const auto allowance=std::min<std::uint64_t>(mask_remaining,payload_remaining);
   tt::AggregateBudget local_mask_budget{allowance};
   auto result=tt::rasterize_document_budgeted(outline,run->font,key.x,key.y,provider.raster_budget,local_mask_budget);
   if(local_mask_budget.remaining>allowance)internal();
   const auto charged=allowance-local_mask_budget.remaining;
   provider.mask_budget.remaining=mask_remaining-charged;
   provider.reserve_payload(static_cast<std::size_t>(charged));
   if(auto* error=std::get_if<tt::RasterError>(&result)) {
    if(*error==tt::RasterError::budget_exceeded)throw Error{AETHER_ERROR_LIMIT_EXCEEDED};
    if(*error==tt::RasterError::out_of_memory)throw Error{AETHER_ERROR_OUT_OF_MEMORY};
    internal();
   }
   auto mask=std::get<tt::RasterOutput>(result).mask;
   validate_generated_mask(mask,run->font,key);
   mask_keys.insert(key);masks.push_back(std::move(mask));
  }
 }
}
}
std::vector<std::shared_ptr<const text::GlyphMaskA8>> finalize_paint(
 NativePaintList& native,const FinalTexts& finals,FontProvider& provider,const FinalControls& controls,uint32_t profile,const char* expected_family,BoxPaintPolicy box_policy) {
 validate_controls(native,provider,box_policy);
 auto* list=NativeListAccess::list(native);
 if(profile!=1&&profile!=2)internal();
 if(profile==1&&(!controls.empty()||!native.control_runs.empty()))internal();
 if(native.control_runs.size()!=controls.size())internal();
 std::set<aether_node_s*> seen_controls;
 for(const auto& entry:native.control_runs){
  if(!entry.owner||!seen_controls.insert(entry.owner).second||!controls.contains(entry.owner))internal();
  const auto& f=controls.at(entry.owner);const auto& a=f.placement;const auto& b=entry.placement;
  if(!a.presentation||a.presentation!=b.presentation||a.presentation->profile!=2||a.text.run!=b.text.run||a.text.baseline!=b.text.baseline||a.occurrence!=b.occurrence||!same(entry.clip,f.clip)||!same(entry.run_rect,f.rect))internal();
  rect(f.clip);
  if(a.presentation->text.empty()){
   if(a.text.run||a.occurrence||entry.push_index!=SIZE_MAX||entry.draw_index!=SIZE_MAX||entry.pop_index!=SIZE_MAX)internal();
   continue;
  }
  if(!a.text.run||!a.occurrence||!finals.contains(a.text.run.get())||entry.push_index>=list->commands.size()||entry.draw_index!=entry.push_index+1||entry.pop_index!=entry.draw_index+1||entry.pop_index>=list->commands.size())internal();
  if(list->commands[entry.push_index].tag!=AETHER_PAINT_PUSH_CLIP||list->commands[entry.draw_index].tag!=AETHER_PAINT_DRAW_TEXT||list->commands[entry.pop_index].tag!=AETHER_PAINT_POP_CLIP||!same(list->commands[entry.push_index].data.push_clip.rect,f.clip)||!same(list->commands[entry.draw_index].data.draw_text.rect,f.rect))internal();
  const auto& m=a.text.run->metrics;const aether_rectf expected{f.clip.x,f.clip.y+std::max(0.f,(f.clip.height-m.height)/2.f),m.width,m.height};
  if(!same(f.rect,expected)||a.text.baseline!=m.baseline)internal();
  bool matched=false;for(const auto& t:native.text_runs)if(t.command_index==entry.draw_index){if(matched||t.placement.run!=a.text.run||t.placement.baseline!=f.rect.y+m.baseline)internal();matched=true;}if(!matched)internal();
 }
 reserve_items(provider,finals.size(),sizeof(std::pair<const text::ShapedRun*,bool>));
 std::set<const text::ShapedRun*> expected;
 std::size_t placed=0;
 for(const auto& [key,final]:finals) {
  product_matches(final,key);
  reserve_count(placed,final.original->glyphs.size(),16384);
  // Builder explicitly omits empty boxes, but never viewport-clipped nonempty
  // text. Account for those omitted zero-area fragments rather than weakening
  // coverage to only the entries that happened to survive.
  bool atomic=false;for(const auto& [_,c]:controls)if(c.placement.text.run.get()==key)atomic=true;
  if(atomic||(final.rect.width>0&&final.rect.height>0))expected.insert(key);
 }
 if(native.text_runs.size()!=expected.size())internal();
 reserve_items(provider,list->commands.size(),sizeof(aether_paint_command_t));
 reserve_items(provider,native.text_runs.size(),sizeof(NativeTextEntry));
 HTML_LTR_STAGE(staging);
 auto commands=list->commands; // shallow staging only; original owns text strings
 auto entries=native.text_runs;
 std::vector<std::shared_ptr<const text::GlyphMaskA8>> masks;
 std::set<MaskKey> mask_keys;
 std::size_t entry_index=0;
 // Ciclo 18 (Cambio 6, Q4): el scroll SI se sigue aqui. Acumulador de
 // scroll espejo de prepare_kernel.h:70-73, CON EL MISMO SIGNO
 // (scroll_x -= push->x; el kernel desplaza con transform + event.scroll,
 // render_kernel.h:258, y event.scroll es el acumulado negado). La fase
 // entra por phase_dx/phase_dy de prepare_masks (prepare_masks :329-330):
 // texto raster_phase(sx_q), sombra (raster_phase(ox_q)+raster_phase(sx_q))%64.
 // FORMA INGENUA PROHIBIDA: raster_phase(current+dx_q+sx_q) (B-TT13).
 // |scroll_acc| <= 65536 lo garantiza prepare (prepare_kernel.h:73);
 // round(acc*64) cabe en int32 en todo caso.
 reserve_items(provider,list->commands.size(),sizeof(std::pair<double,double>));
 std::vector<std::pair<double,double>> transform_stack;
 double transform_acc_x=0.0,transform_acc_y=0.0;
 std::vector<std::pair<double,double>> scroll_stack;
 double scroll_acc_x=0.0,scroll_acc_y=0.0;
 for(std::size_t i=0;i<commands.size();++i) {
  // Ciclo 11: seguir el transform acumulado. Misma aritmetica que
  // validate_controls (:124-137): PUSH guarda el acumulado previo y suma
  // double(m.dx)/double(m.dy); POP restaura. validate_controls ya probo la
  // disciplina de la pila y los topes.
  if(commands[i].tag==AETHER_PAINT_PUSH_TRANSFORM) {
   const auto& m=commands[i].data.push_transform.matrix;
   transform_stack.emplace_back(transform_acc_x,transform_acc_y);
   transform_acc_x+=double(m.dx);transform_acc_y+=double(m.dy);
   continue;
  }
  if(commands[i].tag==AETHER_PAINT_POP_TRANSFORM) {
   if(transform_stack.empty())internal();
   transform_acc_x=transform_stack.back().first;transform_acc_y=transform_stack.back().second;
   transform_stack.pop_back();
   continue;
  }
  if(commands[i].tag==AETHER_PAINT_PUSH_SCROLL_OFFSET) {
   const auto& p=commands[i].data.push_scroll_offset;
   const NativeScrollState* st=nullptr;
   for(const auto& s:native.scroll)if(s.id==p.scroll_container_id){st=&s;break;}
   if(!st)internal();
   scroll_stack.emplace_back(scroll_acc_x,scroll_acc_y);
   scroll_acc_x-=st->x;scroll_acc_y-=st->y;
   continue;
  }
  if(commands[i].tag==AETHER_PAINT_POP_SCROLL_OFFSET) {
   if(scroll_stack.empty())internal();
   scroll_acc_x=scroll_stack.back().first;scroll_acc_y=scroll_stack.back().second;
   scroll_stack.pop_back();
   continue;
  }
  if(commands[i].tag==AETHER_PAINT_DRAW_TEXT_SHADOW) {
   // Ciclo 13 (Cambio 7): la sombra comparte el ShapedRun del
   // DRAW_TEXT que la sigue, con su fase modular propia (§1 Q2).
   // El entry del texto es entries[entry_index] (aun no consumido):
   // se lee por peek, sin consumirlo y sin tocar `expected` (solo
   // el DRAW_TEXT hace expected.erase). La nativa NO se adjunta
   // aqui: el payload ABI draw_text_shadow (aether.h:902) no tiene
   // campo native; la adjunta el snapshot por peek (D9/Cambio 9).
   // Este bucle solo valida la identidad y prepara las mascaras.
   if(entry_index>=entries.size())internal();
   const auto& next_entry=entries[entry_index];
   if(next_entry.command_index<=i)internal();
   auto& sh=commands[i].data.draw_text_shadow;
   auto shadow_original=next_entry.placement.run;
   if(!shadow_original)internal();
   if(!sh.text || std::string_view(sh.text)!=shadow_original->source ||
      !same(sh.rect,finals.at(shadow_original.get()).rect) ||
      std::string_view(sh.font_family,strnlen(sh.font_family,sizeof(sh.font_family)))!=expected_family ||
      sh.font_size!=float(shadow_original->font->size_26_6)/64.f ||
      (sh.font_weight!=400&&sh.font_weight!=700) || sh.text_align!=AETHER_TEXT_ALIGN_START)internal();
   // La fase es la del texto desplazada por el offset, en
   // aritmetica modular (§1 Q2). FORMA INGENUA PROHIBIDA:
   // raster_phase(current+dx_q+offset_q) lanzaria LIMIT_EXCEEDED
   // (misma trampa que B-TT13). Los offsets son exactos en 1/64:
   // el kernel verifica la rejilla con grid() antes del lookup y
   // la admision acota |offset|<=8192, asi que caben en int32.
   // La fase adicional es raster_phase(ox_q), NO (phase_x+ox_q)%64
   // literal: con offsets fraccionarios negativos el `%` de C++
   // da -32 en vez de 32 (m2 de B; lo cubre S-TS26/B-TS26, W12).
   // raster_phase ya normaliza el negativo (remainder+64,
   // raster_coordinate.h:88-91).
   const auto ox_q=static_cast<std::int32_t>(std::round(double(sh.shadow.offset_x)*64.0));
   const auto oy_q=static_cast<std::int32_t>(std::round(double(sh.shadow.offset_y)*64.0));
   const auto sx_q=static_cast<std::int32_t>(std::round(scroll_acc_x*64.0));
   const auto sy_q=static_cast<std::int32_t>(std::round(scroll_acc_y*64.0));
   // final/scale/glyphs en alcance (M3 de B): la sombra usa el
   // MISMO run y el MISMO product que el texto, con sus valores
   // propios de origen/escala/fase. qx NO se pasa (el ayudante no
   // lo necesita: solo el texto lo usa en :384 para t.rect.x).
   // La copia de glyphs de la sombra se descarta: la sombra no
   // reconstruye ningun run (:381-382 son solo del texto).
   const auto& final_sh=finals.at(shadow_original.get());
   const auto& product_sh=*final_sh.product;
   const double scale_sh=double(shadow_original->font->size_26_6)/64/product_sh.binding->face()->units_per_em();
   auto glyphs_sh=shadow_original->glyphs;
   prepare_masks(shadow_original, product_sh, final_sh.rect.x, scale_sh,
       quantize_absolute(next_entry.placement.baseline),
       static_cast<std::int32_t>(std::round(transform_acc_x*64.0)),
       static_cast<std::int32_t>(std::round(transform_acc_y*64.0)),
       (raster_phase(ox_q)+raster_phase(sx_q))%64, (raster_phase(oy_q)+raster_phase(sy_q))%64, glyphs_sh, provider, mask_keys, masks);
   // Desviacion D4 (defecto del plan, Cambio 7): la rect de la sombra
   // se reescribe con la misma geometria de staging que la del texto
   // (:480-482). El texto reescribe rect.x en rejilla 1/64 y
   // rect.y = baseline_cuantizada - metrics.baseline; sin la misma
   // reescritura, validate_native_text(TextShadow) en el snapshot
   // falla: la nativa adjunta lleva el baseline ya cuantizado
   // (qy/64) pero la rect seguiria con la y del layout (medido:
   // baseline 17.546875, rect.y 0, metrics.baseline 17.539062).
   // El grid() del kernel sobre rect.x tambien exige la x en rejilla.
   // El chequeo de identidad de arriba ya valido la rect original
   // contra final.rect; la reescritura usa los mismos qx/qy que el
   // bloque DRAW_TEXT calculara para el texto (mismo entry, aun no
   // consumido, mismo valor original en ambos sitios).
   const auto qx_sh=quantize_absolute(final_sh.rect.x);
   const auto qy_sh=quantize_absolute(next_entry.placement.baseline);
   sh.rect.x=float(qx_sh)/64;
   sh.rect.y=float(qy_sh)/64-shadow_original->metrics.baseline;
   if(sh.rect.y+shadow_original->metrics.baseline!=float(qy_sh)/64)internal();
   rect(sh.rect);
   continue;
  }
  if(commands[i].tag!=AETHER_PAINT_DRAW_TEXT)continue;
  if(entry_index>=entries.size())internal();
  auto& entry=entries[entry_index++];
  auto original=entry.placement.run;
  if(entry.command_index!=i||!original||!expected.erase(original.get()))internal();
  const auto& final=finals.at(original.get());const auto& product=*final.product;
  auto& t=commands[i].data.draw_text;
  if(!t.text||std::string_view(t.text)!=original->source||!same(t.rect,final.rect)||
     !std::isfinite(entry.placement.baseline)||
     entry.placement.baseline!=final.rect.y+original->metrics.baseline||
     t.font_size!=float(original->font->size_26_6)/64.f||
     std::string_view(t.font_family,strnlen(t.font_family,sizeof(t.font_family)))!=expected_family||
     (t.font_weight!=400&&t.font_weight!=700)||t.text_align!=AETHER_TEXT_ALIGN_START||t.wrap)internal();
  if(original->font->source!=(t.font_weight==700?provider.bold_source():provider.regular_source()))internal();
  opaque(t.color);
  if(final.verify_color&&(t.color.r!=final.color.r||t.color.g!=final.color.g||t.color.b!=final.color.b||t.color.a!=final.color.a))internal();
  const double scale=double(original->font->size_26_6)/64/product.binding->face()->units_per_em();
  const auto qx=quantize_absolute(t.rect.x),qy=quantize_absolute(entry.placement.baseline);
  // Ciclo 11: desplazamiento acumulado en 1/64 px. validate_controls ya
  // probo |acc| <= 65536, asi que round(acc*64) cabe en int32.
  const auto dx_q=static_cast<std::int32_t>(std::round(transform_acc_x*64.0));
  const auto dy_q=static_cast<std::int32_t>(std::round(transform_acc_y*64.0));
  const auto sx_q=static_cast<std::int32_t>(std::round(scroll_acc_x*64.0));
  const auto sy_q=static_cast<std::int32_t>(std::round(scroll_acc_y*64.0));
  auto glyphs=original->glyphs;
  prepare_masks(original,product,final.rect.x,scale,qy,dx_q,dy_q,raster_phase(sx_q),raster_phase(sy_q),glyphs,provider,mask_keys,masks);
  validate_run_transport(original->source,glyphs,original->metrics.width,original->metrics.height,original->metrics.baseline);
  entry.placement.run=std::make_shared<const text::ShapedRun>(original->font,original->source,std::move(glyphs),original->metrics);
  // Only staging paint geometry changes. Logical boxes/metrics stay untouched.
  t.rect.x=float(qx)/64;
  entry.placement.baseline=float(qy)/64;
  t.rect.y=entry.placement.baseline-original->metrics.baseline;
  if(t.rect.y+original->metrics.baseline!=entry.placement.baseline)internal();
  rect(t.rect);
 }
 if(entry_index!=entries.size()||!expected.empty())internal();
 // All allocations and checks finished; no throwable operation after publishing
 // this staging pair. NativePaintList retains ownership of the same C strings.
 list->commands.swap(commands);native.text_runs.swap(entries);
 return masks;
}
} // namespace aether::rendering::html_ltr
