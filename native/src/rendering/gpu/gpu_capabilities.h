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

namespace aether::rendering::gpu {

inline constexpr resolved::BackendCapabilities gpu_capabilities = [] {
  resolved::BackendCapabilities c{};
  c.dpi_mask = 1 | 2 | 4 | 8;      // como la CPU: la geometría ya llega en píxeles de dispositivo
  c.rounded_shapes = true;         // T6.4: rellenos y trazos con radio
  c.non_uniform_fills = true;      // T6.4: radios por esquina y elípticos
  c.non_uniform_strokes = true;
  // Pendiente: recortes redondeados, bordes, sombras, degradados, imágenes y
  // texto (T6.4 a T6.9). Hasta entonces esos cuadros se rechazan.
  return c;
}();

}  // namespace aether::rendering::gpu
#endif
