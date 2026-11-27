#include "aether/rendering/preparation/aether_command_source.hpp"
#include <new>
#include <utility>
#include <span>
#include "../border_groups.h"
#include "../native_paint_list.h"
#include "../display_list_types.h"
#include <algorithm>
#include <unordered_set>
#include "native_text_validation.h"

namespace aether::rendering::preparation {
namespace {
bool cancelled(Cancellation* cancellation) noexcept {
 return cancellation && cancellation->cancelled();
}
struct CommandGuard {
 const AetherApi& api;
 aether_paint_command_t& command;
 ~CommandGuard() noexcept { api.free_command(&command); }
};
std::optional<std::size_t> bounded_length(const char* text, std::size_t capacity) noexcept {
 for (std::size_t i = 0; i < capacity; ++i) {
  if (text[i] == '\0') return i;
 }
 return std::nullopt;
}
using CopyResult = std::variant<Command, ErrorCode>;
CopyResult copy_command(const aether_paint_command_t& source, std::size_t string_bytes,
 std::span<const NativeScrollState> scroll, bool native_scroll, bool trusted_gradient,
 std::span<const NativeImageEntry> images, std::size_t command_index) {
 const auto lookup=[&](std::int64_t id)->const NativeScrollState* {
  const auto it=std::lower_bound(scroll.begin(),scroll.end(),id,[](const auto& a,auto key){return a.id<key;});
  return it!=scroll.end()&&it->id==id?&*it:nullptr;
 };
 switch (source.tag) {
 case AETHER_PAINT_FILL_ROUNDED_RECT: {
  const auto& p = source.data.fill_rounded_rect;
  return Command{Fill{p.rect, p.radii, p.color}};
 }
 case AETHER_PAINT_STROKE_ROUNDED_RECT: {
  const auto& p = source.data.stroke_rounded_rect;
  return Command{Stroke{p.rect, p.radii, p.stroke_width, p.color}};
 }
 case AETHER_PAINT_DRAW_TEXT: {
  const auto& p = source.data.draw_text;
  if (!p.text) return ErrorCode::INVALID_PAYLOAD;
  const auto text_length = bounded_length(p.text, max_text_bytes + 1);
  if (!text_length) return ErrorCode::LIMIT_EXCEEDED;
  const auto family_length = bounded_length(p.font_family, sizeof(p.font_family));
  if (!family_length) return ErrorCode::INVALID_PAYLOAD;
  // Check the budget before allocating either string. Subtractions cannot wrap.
  if (string_bytes > max_string_bytes || *text_length > max_string_bytes - string_bytes ||
      *family_length > max_string_bytes - string_bytes - *text_length)
   return ErrorCode::LIMIT_EXCEEDED;
  return Command{Text{std::string(p.text, *text_length), p.rect,
   std::string(p.font_family, *family_length), p.font_size, p.font_weight,
   p.text_align, p.color, p.wrap, std::nullopt}};
 }
 case AETHER_PAINT_DRAW_TEXT_SHADOW: {
  const auto& p = source.data.draw_text_shadow;
  if (!p.text) return ErrorCode::INVALID_PAYLOAD;
  const auto text_length = bounded_length(p.text, max_text_bytes + 1);
  if (!text_length) return ErrorCode::LIMIT_EXCEEDED;
  const auto family_length = bounded_length(p.font_family, sizeof(p.font_family));
  if (!family_length) return ErrorCode::INVALID_PAYLOAD;
  if (string_bytes > max_string_bytes || *text_length > max_string_bytes - string_bytes ||
      *family_length > max_string_bytes - string_bytes - *text_length)
   return ErrorCode::LIMIT_EXCEEDED;
  return Command{TextShadow{std::string(p.text, *text_length), p.rect,
   std::string(p.font_family, *family_length), p.font_size, p.font_weight,
   p.text_align, p.shadow, p.wrap, std::nullopt}};
 }
 case AETHER_PAINT_PUSH_CLIP: {
  const auto& p = source.data.push_clip;
  return Command{PushClip{p.rect, p.radii}};
 }
 case AETHER_PAINT_POP_CLIP: return Command{PopClip{}};
 case AETHER_PAINT_PUSH_TRANSFORM:
  return Command{PushTransform{source.data.push_transform.matrix}};
 case AETHER_PAINT_POP_TRANSFORM: return Command{PopTransform{}};
 case AETHER_PAINT_BEGIN_PAINT_CHUNK:
  return Command{BeginChunk{source.data.paint_chunk.style_node_id}};
 case AETHER_PAINT_END_PAINT_CHUNK:
  return Command{EndChunk{source.data.paint_chunk.style_node_id}};
 case AETHER_PAINT_DRAW_BOX_SHADOW: {
  const auto& p = source.data.draw_box_shadow;
  return Command{BoxShadow{p.rect,p.radii,p.shadow}};
 }
 case AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT: {
  if(!trusted_gradient)return ErrorCode::UNSUPPORTED_TAG;
  const auto& p=source.data.fill_rounded_rect_gradient;
  if(p.gradient.stop_count<2 || std::size_t(p.gradient.stop_count)>max_gradient_stops || !p.gradient.stops)return ErrorCode::LIMIT_EXCEEDED;
  LinearGradientFill g;
  g.rect=p.rect;g.gradient_rect=p.gradient_rect;g.radii=p.radii;
  g.direction_x=p.gradient.direction_x;g.direction_y=p.gradient.direction_y;g.opacity=p.opacity;
  g.stops.reserve(p.gradient.stop_count);
  for(std::size_t i=0;i<std::size_t(p.gradient.stop_count);++i)g.stops.push_back({p.gradient.stops[i].offset,p.gradient.stops[i].color});
  return Command{std::move(g)};
 }
 case AETHER_PAINT_DRAW_BACKGROUND_IMAGE: {
  const auto& p = source.data.draw_background_image;
  // Regla 1 (orden fijado por test_aether_command_source.cpp): la geometría
  // sin resolver rechaza antes que cualquier validación de payload — un
  // comando a cero (rects a cero) daría INVALID_PAYLOAD por la regla 3.
  if (!p.has_resolved_geometry) return ErrorCode::UNSUPPORTED_TAG;
  // Regla 2: sin entrada en el sidecar con command_index == i → recurso ausente.
  const auto it = std::lower_bound(images.begin(), images.end(), command_index,
    [](const NativeImageEntry& e, std::size_t index) { return e.command_index < index; });
  if (it == images.end() || it->command_index != command_index) return ErrorCode::UNSUPPORTED_TAG;
  // Regla 3: payload inválido. (Una imagen nula pasa a validate_command, que
  // la rechaza con INVALID_PAYLOAD; aquí solo se valida el payload ABI.)
  if (!std::isfinite(p.source_rect.x) || !std::isfinite(p.source_rect.y) ||
      !std::isfinite(p.source_rect.width) || !std::isfinite(p.source_rect.height) ||
      p.source_rect.width <= 0 || p.source_rect.height <= 0 ||
      !std::isfinite(p.destination_rect.x) || !std::isfinite(p.destination_rect.y) ||
      !std::isfinite(p.destination_rect.width) || !std::isfinite(p.destination_rect.height) ||
      p.destination_rect.width <= 0 || p.destination_rect.height <= 0 ||
      !std::isfinite(p.opacity) || p.opacity < 0 || p.opacity > 1 ||
      p.repeat_x < AETHER_BACKGROUND_REPEAT || p.repeat_x > AETHER_BACKGROUND_ROUND ||
      p.repeat_y < AETHER_BACKGROUND_REPEAT || p.repeat_y > AETHER_BACKGROUND_ROUND ||
      p.size_kind < AETHER_BACKGROUND_SIZE_AUTO || p.size_kind > AETHER_BACKGROUND_SIZE_CONTAIN)
   return ErrorCode::INVALID_PAYLOAD;
  return Command{Image{p.destination_rect, p.source_rect, p.opacity, it->image}};
 }
 case AETHER_PAINT_DRAW_TEXT_GRADIENT:
 case AETHER_PAINT_FILL_BORDER_SIDE:
 case AETHER_PAINT_APPLY_BACKDROP_FILTER:
  return ErrorCode::UNSUPPORTED_TAG;
 case AETHER_PAINT_PUSH_SCROLL_OFFSET: {
  if(!native_scroll)return ErrorCode::UNSUPPORTED_TAG;
  const auto* s=lookup(source.data.push_scroll_offset.scroll_container_id);
  if(!s)return ErrorCode::INVALID_PAYLOAD;
  return Command{PushScroll{s->id,s->x,s->y}};
 }
 case AETHER_PAINT_POP_SCROLL_OFFSET:
  if(!native_scroll)return ErrorCode::UNSUPPORTED_TAG;
  return Command{PopScroll{}};
 case AETHER_PAINT_DRAW_SCROLLBAR_CHROME: {
  if(!native_scroll)return ErrorCode::UNSUPPORTED_TAG;
  const auto* s=lookup(source.data.draw_scrollbar_chrome.scroll_container_id);
  if(!s)return ErrorCode::INVALID_PAYLOAD;
  return Command{ScrollChrome{s->chrome}};
 }
 default: return ErrorCode::UNKNOWN_TAG;
 }
}
} // namespace

SnapshotResult snapshot_with_border_groups(const AetherApi& api, aether_display_list_t list,
                                 std::span<const aether_border_group_range> groups, Cancellation* cancellation, std::span<const NativeScrollState> scroll, bool native_scroll, std::span<const NativeTextEntry> text_runs, bool native_text, bool native_gradients, std::span<const NativeImageEntry> images) noexcept {
 std::optional<std::size_t> index;
 std::optional<int> tag;
 try {
  if (cancelled(cancellation)) return Error{ErrorCode::CANCELLED};
  if (!api.abi_version || !api.abi_capabilities || !api.paint_command_size ||
      !api.get_count || !api.get_command || !api.free_command)
   return Error{ErrorCode::INVALID_API};
  if (!list) return Error{ErrorCode::INVALID_LIST};
  if (api.abi_version() != AETHER_ABI_VERSION_CURRENT) return Error{ErrorCode::ABI_VERSION};
  if ((api.abi_capabilities() & AETHER_CAPABILITY_DISPLAY_LIST) == 0)
   return Error{ErrorCode::ABI_CAPABILITY};
  if (api.paint_command_size() != sizeof(aether_paint_command_t)) return Error{ErrorCode::ABI_SIZE};
  const auto count = api.get_count(list);
  if (count < 0 || static_cast<std::size_t>(count) > max_commands)
   return Error{ErrorCode::COMMAND_COUNT};
  // Inspect the original native owned commands, not cloned ABI pointers and
  // not an index-only evidence sidecar. Bound clone work before get_command.
  if(native_gradients) {
   if(list->native_gradient_unproven)return Error{ErrorCode::UNSUPPORTED_TAG};
   std::size_t stops=0;
   for(const auto& item:list->commands) {
    if(cancelled(cancellation))return Error{ErrorCode::CANCELLED};
    if(item.tag!=AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT)continue;
    const auto& g=item.data.fill_rounded_rect_gradient.gradient;
    if(g.stop_count<2 || std::size_t(g.stop_count)>max_gradient_stops || std::size_t(g.stop_count)>max_frame_gradient_stops-stops)
     return Error{ErrorCode::LIMIT_EXCEEDED};
    if(!g.stops || !list->native_srgb_gradients.contains(g.stops))return Error{ErrorCode::UNSUPPORTED_TAG};
    stops+=g.stop_count;
   }
  }
  std::size_t previous_end=0;
  for(const auto& g:groups) {
   if(!g.count || g.count>4 || g.first<previous_end || g.first>std::size_t(count) || g.count>std::size_t(count)-g.first)
    return Error{ErrorCode::INVALID_PAYLOAD};
   previous_end=g.first+g.count;
  }
  std::size_t previous_text=0;
  bool first_text=true;
  std::size_t text_group=0;
  for(const auto& entry:text_runs) {
   if(entry.command_index>=std::size_t(count) || (!first_text && entry.command_index<=previous_text))return Error{ErrorCode::INVALID_PAYLOAD};
   first_text=false;previous_text=entry.command_index;
   while(text_group<groups.size() && groups[text_group].first+groups[text_group].count<=entry.command_index)++text_group;
   if(text_group<groups.size() && entry.command_index>=groups[text_group].first)return Error{ErrorCode::INVALID_PAYLOAD};
  }
  // Imagen: mismo patrón que text_runs (índices estrictamente crecientes,
  // dentro de rango y fuera de los grupos de bordes).
  std::size_t previous_image=0;
  bool first_image=true;
  std::size_t image_group=0;
  for(const auto& entry:images) {
   if(entry.command_index>=std::size_t(count) || (!first_image && entry.command_index<=previous_image))return Error{ErrorCode::INVALID_PAYLOAD};
   first_image=false;previous_image=entry.command_index;
   while(image_group<groups.size() && groups[image_group].first+groups[image_group].count<=entry.command_index)++image_group;
   if(image_group<groups.size() && entry.command_index>=groups[image_group].first)return Error{ErrorCode::INVALID_PAYLOAD};
  }
  std::size_t text_index=0;
  std::size_t image_index=0;
  // Ciclo 13 (D9): contador de sombras consecutivas sin cerrar (racha
  // abierta). Solo la cierra un DRAW_TEXT; cualquier otro comando con
  // una racha abierta es INVALID_PAYLOAD (adyacencia estricta).
  std::size_t shadow_run=0;
  std::unordered_set<const DecodedImage*> seen_images;
  std::uint64_t frame_image_bytes=0;
  NativeTextBudget native_budget;
  std::size_t group_index=0;
  Snapshot snapshot;
  snapshot.native_text_required=native_text;
  snapshot.commands.reserve(static_cast<std::size_t>(count));
  std::size_t string_bytes = 0;
  for (std::int32_t i = 0; i < count; ++i) {
   index = static_cast<std::size_t>(i);
   tag.reset();
   if (cancelled(cancellation)) return Error{ErrorCode::CANCELLED, index};
   if(group_index<groups.size() && groups[group_index].first==std::size_t(i)) {
    const auto g=groups[group_index++]; BorderGroup border;
    const auto same_rect=[](Rect a,Rect b){return a.x==b.x && a.y==b.y && a.width==b.width && a.height==b.height;};
    const auto same_radii=[](Radii a,Radii b){return a.top_left_x==b.top_left_x && a.top_left_y==b.top_left_y && a.top_right_x==b.top_right_x && a.top_right_y==b.top_right_y && a.bottom_left_x==b.bottom_left_x && a.bottom_left_y==b.bottom_left_y && a.bottom_right_x==b.bottom_right_x && a.bottom_right_y==b.bottom_right_y;};
    for(std::size_t j=0;j<g.count;++j) {
     if(cancelled(cancellation))return Error{ErrorCode::CANCELLED,index};
     aether_paint_command_t item{};
     if(api.get_command(list,i+std::int32_t(j),&item)!=AETHER_OK)return Error{ErrorCode::GET_COMMAND_FAILED,index};
     const CommandGuard item_guard{api,item};
     if(item.tag!=AETHER_PAINT_FILL_BORDER_SIDE)return Error{ErrorCode::INVALID_PAYLOAD,index};
     const auto& s=item.data.fill_border_side;
     if(s.side<0 || s.side>3 || border.sides[s.side].present)return Error{ErrorCode::INVALID_PAYLOAD,index};
     if(j==0){border.outer=s.outer_rect;border.inner=s.inner_rect;border.outer_radii=s.outer_radii;border.inner_radii=s.inner_radii;}
     else if(!same_rect(border.outer,s.outer_rect) || !same_rect(border.inner,s.inner_rect) || !same_radii(border.outer_radii,s.outer_radii) || !same_radii(border.inner_radii,s.inner_radii))return Error{ErrorCode::INVALID_PAYLOAD,index};
     border.sides[s.side]={true,s.style,s.color};
    }
    Command cmd{border}; if(auto e=validate_command(cmd,string_bytes))return Error{*e,index};
    snapshot.commands.push_back(std::move(cmd));i+=std::int32_t(g.count)-1;continue;
   }
   aether_paint_command_t source{};
   if (api.get_command(list, i, &source) != AETHER_OK)
    return Error{ErrorCode::GET_COMMAND_FAILED, index};
   const CommandGuard guard{api, source};
   tag = static_cast<int>(source.tag);
   if (cancelled(cancellation)) return Error{ErrorCode::CANCELLED, index, tag};
   auto copied = copy_command(source, string_bytes,scroll,native_scroll,native_gradients && source.tag==AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT,images,std::size_t(i));
   if (const auto* error = std::get_if<ErrorCode>(&copied)) return Error{*error, index, tag};
   auto& command = std::get<Command>(copied);
   if(native_text) {
    const bool has_entry=text_index<text_runs.size() && text_runs[text_index].command_index==std::size_t(i);
    auto* t=std::get_if<Text>(&command);
    if(bool(t)!=has_entry)return Error{ErrorCode::INVALID_PAYLOAD,index,tag};
    if(t) {
     const auto& placement=text_runs[text_index++].placement;
     t->native=NativeText{placement.run,placement.baseline};
     if(auto e=native_budget.add(*t))return Error{*e,index,tag};
    }
    // Ciclo 13 (D9): la sombra toma prestada la nativa del texto que
    // la sigue (peek sin consumir). Adyacencia estricta: una racha de
    // sombras solo puede cerrarla un DRAW_TEXT; cualquier otro comando
    // con una racha abierta es INVALID_PAYLOAD.
    auto* sh=std::get_if<TextShadow>(&command);
    if(sh){
     if(text_index>=text_runs.size() || text_runs[text_index].command_index<=std::size_t(i))return Error{ErrorCode::INVALID_PAYLOAD,index,tag};
     const auto& placement=text_runs[text_index].placement;
     sh->native=NativeText{placement.run,placement.baseline};
     if(auto e=native_budget.add(*sh))return Error{*e,index,tag};
     ++shadow_run;
    } else {
     if(shadow_run>0 && !t)return Error{ErrorCode::INVALID_PAYLOAD,index,tag};
     shadow_run=0;
    }
   }
   // Regla 2b (§2.2.6): espejo exacto del chequeo de texto — la siguiente
   // entrada del sidecar debe corresponder a este comando si y solo si el
   // comando copiado es un Image resuelto. Sin resolver, la regla 1 ya
   // disparó en copy_command y nunca se consume entrada.
   const bool has_image_entry=image_index<images.size() && images[image_index].command_index==std::size_t(i);
   auto* img=std::get_if<Image>(&command);
   if(bool(img)!=has_image_entry)return Error{ErrorCode::INVALID_PAYLOAD,index,tag};
   if(img) {
    ++image_index;
    // Acumulación total por frame (§2.2.5): cada DecodedImage suma una sola
    // vez, por identidad del shared_ptr; el rechazo por presupuesto precede
    // a la validación de campos. Suma con guarda anti-overflow.
    if(img->image && seen_images.insert(img->image.get()).second) {
     const auto bytes=img->image->pixels.size();
     constexpr std::uint64_t max_frame_image_bytes=64u*1024u*1024u;
     if(bytes>max_frame_image_bytes-frame_image_bytes)return Error{ErrorCode::LIMIT_EXCEEDED,index,tag};
     frame_image_bytes+=bytes;
    }
   }
   if (const auto error = validate_command(command, string_bytes)) return Error{*error, index, tag};
   snapshot.commands.push_back(std::move(command));
  }
  if (cancelled(cancellation)) return Error{ErrorCode::CANCELLED, index, tag};
  if(text_index!=text_runs.size())return Error{ErrorCode::INVALID_PAYLOAD,index,tag};
  if(image_index!=images.size())return Error{ErrorCode::INVALID_PAYLOAD,index,tag};
  // Ciclo 13 (D9): ninguna racha de sombras puede quedar abierta al final
  // (el ultimo comando no-texto ya habria fallado; assert explicito).
  if(shadow_run!=0)return Error{ErrorCode::INVALID_PAYLOAD,index,tag};
  return snapshot;
 } catch (const std::bad_alloc&) {
  return Error{ErrorCode::OUT_OF_MEMORY, index, tag};
 }
}
SnapshotResult snapshot_commands(const AetherApi& api,aether_display_list_t list,Cancellation* c) noexcept {
 return snapshot_with_border_groups(api,list,{},c,{},false,{},false,false,{});
}
} // namespace aether::rendering::preparation
