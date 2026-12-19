#pragma once
// T1.4, primer paso: un solo sitio traduce los comandos públicos de geometría
// que no necesitan recursos, canales laterales ni normalización: rellenos,
// trazos, sombras de caja, recortes, transformaciones y marcas de trozo.
// Lo usan los dos traductores de la lista pública (la captura de la ruta
// general y `aether_command_source.cpp`), así que no pueden divergir en ellos.
// El resto de comandos (texto, degradados, bordes por lado, imágenes, scroll)
// todavía se traduce en cada uno; la lista de diferencias está en el roadmap.
#include "aether/rendering/preparation/paint_snapshot.hpp"

namespace aether::rendering::preparation {

// Etiquetas que traduce translate_public_geometry. Quien llama las pone como
// etiquetas de su propio switch para despachar una sola vez por comando.
#define AETHER_PUBLIC_GEOMETRY_CASES \
 case AETHER_PAINT_FILL_ROUNDED_RECT: case AETHER_PAINT_STROKE_ROUNDED_RECT: \
 case AETHER_PAINT_DRAW_BOX_SHADOW: case AETHER_PAINT_PUSH_CLIP: case AETHER_PAINT_POP_CLIP: \
 case AETHER_PAINT_PUSH_TRANSFORM: case AETHER_PAINT_POP_TRANSFORM: \
 case AETHER_PAINT_BEGIN_PAINT_CHUNK: case AETHER_PAINT_END_PAINT_CHUNK: \
 case AETHER_PAINT_BEGIN_OPACITY_GROUP: case AETHER_PAINT_END_OPACITY_GROUP

// Llama a `emit` con el comando ya construido y devuelve true, o devuelve false
// si la etiqueta no es de geometria simple. `emit` recibe el tipo concreto
// (Fill, Stroke...) para que quien llama lo construya en su sitio sin copiar
// la variante entera: en la captura de cada cuadro eso se nota.
template<class Emit> inline bool translate_public_geometry(const aether_paint_command_t& c,Emit&& emit) {
 switch(c.tag) {
 case AETHER_PAINT_FILL_ROUNDED_RECT: {const auto& d=c.data.fill_rounded_rect;emit(Fill{d.rect,d.radii,d.color});return true;}
 case AETHER_PAINT_STROKE_ROUNDED_RECT: {const auto& d=c.data.stroke_rounded_rect;emit(Stroke{d.rect,d.radii,d.stroke_width,d.color});return true;}
 case AETHER_PAINT_DRAW_BOX_SHADOW: {const auto& d=c.data.draw_box_shadow;emit(BoxShadow{d.rect,d.radii,d.shadow});return true;}
 case AETHER_PAINT_PUSH_CLIP: {const auto& d=c.data.push_clip;emit(PushClip{d.rect,d.radii});return true;}
 case AETHER_PAINT_POP_CLIP: emit(PopClip{});return true;
 case AETHER_PAINT_PUSH_TRANSFORM: emit(PushTransform{c.data.push_transform.matrix});return true;
 case AETHER_PAINT_POP_TRANSFORM: emit(PopTransform{});return true;
 case AETHER_PAINT_BEGIN_PAINT_CHUNK: emit(BeginChunk{c.data.paint_chunk.style_node_id});return true;
 case AETHER_PAINT_END_PAINT_CHUNK: emit(EndChunk{c.data.paint_chunk.style_node_id});return true;
 // ABI 0.52: grupos de opacidad de la lista publica (la preparacion valida ids,
 // padres, anidamiento y opacidad igual que con los grupos nativos).
 case AETHER_PAINT_BEGIN_OPACITY_GROUP: {const auto& d=c.data.opacity_group;emit(BeginOpacity{d.group_id,d.parent_id,d.opacity});return true;}
 case AETHER_PAINT_END_OPACITY_GROUP: emit(EndOpacity{c.data.opacity_group.group_id});return true;
 default: return false;
 }
}

} // namespace aether::rendering::preparation
