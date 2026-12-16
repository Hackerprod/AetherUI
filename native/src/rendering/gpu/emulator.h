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
#include <cstdint>
#include <vector>

namespace aether::rendering::gpu {

// Pinta `list` sobre una superficie BGRA8 premultiplicada de arriba abajo,
// limpia a transparente. Devuelve width*height*4 bytes.
std::vector<std::uint8_t> emulate(const DrawList& list);

}  // namespace aether::rendering::gpu
#endif
