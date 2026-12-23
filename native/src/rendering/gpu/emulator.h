// Emulador del backend GPU en C++ (T6.1, pruebas de Linux).
//
// Ejecuta una gpu::DrawList como lo haría el dispositivo: cada figura recorre
// su caja de píxeles con la misma función del pixel shader
// (shaders/coverage.hlsli, compilada aquí como C++ con float de 32 bits), la
// mezcla ONE / INV_SRC_ALPHA se hace con la aritmética entera de la CPU y cada
// capa es una superficie transparente que se compone al cerrarla. Sirve para
// comparar en Linux, píxel a píxel, lo que pintará la GPU con lo que pinta el
// backend de CPU, y como referencia para la prueba de Windows.
#ifndef AETHER_RENDERING_GPU_EMULATOR_H
#define AETHER_RENDERING_GPU_EMULATOR_H

#include "draw_list.h"
#include "list_damage.h"
#include <cstdint>
#include <vector>

namespace aether::rendering::gpu {

// Copia en memoria de la textura del atlas de glifos (T6.5): las páginas que
// el dispositivo guarda entre cuadros, con las subidas de cada lista.
struct AtlasImage {
  std::vector<std::uint8_t> texels = std::vector<std::uint8_t>(std::size_t(atlas_page_size) * atlas_page_size * atlas_max_pages);
  AtlasState last{};
  // T6.8: páginas del atlas de imágenes (BGRA8), reservadas al primer uso.
  std::vector<std::uint8_t> image_texels;
  AtlasState last_images{};
  // Sube las máscaras nuevas de la lista; false si la lista supone un
  // estado del atlas que esta copia no tiene (ver AtlasState).
  bool apply(const DrawList& list);
};

// Pinta `list` sobre una superficie BGRA8 premultiplicada de arriba abajo,
// limpia a transparente. Devuelve width*height*4 bytes. Sin atlas, las
// máscaras salen solo de las subidas de esta lista (atlas nuevo por cuadro).
// Con atlas, vacío si la lista no le sigue (como el dispositivo).
std::vector<std::uint8_t> emulate(const DrawList& list);
std::vector<std::uint8_t> emulate(const DrawList& list, AtlasImage& atlas);
// T6.17: como Device::render_cut, repinta en `pixels` (lo que guarda el
// destino) solo las cajas del corte. false si el atlas no sigue a la lista o
// el tamaño no es el suyo.
bool emulate_cut(const DrawList& list, const Cut& cut, AtlasImage& atlas, std::vector<std::uint8_t>& pixels);

}  // namespace aether::rendering::gpu
#endif
