// Capacidades del backend GPU propio (T6.1 en adelante).
//
// Lo que el codificador (encoder.h) sabe convertir en figuras de la GPU y lo
// que los shaders pintan. Igual que en la CPU, lo que no está aquí se rechaza
// entero con su motivo (resolved::Refusal), nunca se aproxima. Cada paso de la
// Fase 6 que añade un rasterizado añade aquí su capacidad, y la prueba
// test_gpu_encoder fija la tabla para que no crezca sin su prueba.
#ifndef AETHER_RENDERING_GPU_CAPABILITIES_H
#define AETHER_RENDERING_GPU_CAPABILITIES_H

#include "../resolved/backend_capabilities.h"
#include "../resolved/resolved_frame.h"

namespace aether::rendering::gpu {

inline constexpr resolved::BackendCapabilities gpu_capabilities = [] {
  resolved::BackendCapabilities c{};
  c.dpi_mask = 1 | 2 | 4 | 8;      // como la CPU: la geometría ya llega en píxeles de dispositivo
  c.rounded_shapes = true;         // T6.4: rellenos y trazos con radio
  c.non_uniform_fills = true;      // T6.4: radios por esquina y elípticos
  c.non_uniform_strokes = true;
  // T6.4, segundo paso: grupos de bordes con esquinas rectas, los ocho estilos
  // que pinta la CPU, con sus mismos límites para el discontinuo.
  {
    using S = resolved::BorderStyle;  // mismos valores que AETHER_BORDER_STYLE_*
    for (const S style : {S::solid, S::dashed, S::dotted, S::double_line, S::groove, S::ridge, S::inset, S::outset})
      c.border_styles |= 1u << unsigned(style);
  }
  c.dashed_min_thickness = 1.0 / 64;
  c.dashed_max_thickness = 8192;
  c.dashed_max_segments = 4096;
  // T6.4, tercer paso: grupos de bordes con radios: lados lisos, doble,
  // groove, ridge, inset y outset. Cuarto paso: discontinuo con radios.
  // Quinto paso: punteado con radios (los discos de rounded_dot).
  c.rounded_borders = true;
  c.rounded_layered_borders = true;
  c.rounded_dashed_borders = true;
  c.rounded_dotted_borders = true;
  // T6.9: recortes con radio, uniformes, por esquina o elípticos, anidados
  // (cadena de curvas por figura) y con bordes dentro, como la CPU de T4.7.
  c.rounded_clips = true;
  c.non_uniform_clips = true;
  c.nested_rounded_clips = true;
  c.borders_in_rounded_clip = true;
  // T6.5: texto con máscaras A8 y sombras de texto sin desenfoque, con el
  // mismo límite de desplazamiento que la CPU.
  c.text_shadow_max_offset = 8192;
  // T6.6: degradados lineales, también con radios por esquina o elípticos.
  c.non_uniform_gradients = true;
  // T6.7: sombras exteriores rectangulares, con desenfoque y expansión, también
  // bajo recortes con radio, con los mismos límites que la CPU. Segunda parte:
  // también con radios (rounded_shadows), salvo bajo un recorte con radio, que
  // el codificador rechaza. Las interiores, todavía no.
  c.shadows_in_rounded_clip = true;
  c.rounded_shadows = true;
  c.shadow_max_extent = 8192;
  c.shadow_max_blur = 64;
  c.shadow_min_blur = 0;  // como la CPU (T4.2): desenfoque menor que 1 px en forma cerrada
  // T6.11: filtro de fondo: colores y un desenfoque de cualquier radio. Una
  // cadena con dos desenfoques separados por un color la pinta la CPU.
  c.backdrop_filters = true;
  // T6.8: imágenes (tramos de imagen de fondo) en un atlas BGRA8 que dura entre
  // cuadros; una imagen de más de 2048 px de lado la pinta la CPU.
  return c;
}();

}  // namespace aether::rendering::gpu
#endif
