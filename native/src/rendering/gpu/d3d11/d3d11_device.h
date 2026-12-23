// Dispositivo Direct3D 11 del backend GPU (T6.1, T6.2, T6.3).
//
// Única puerta de entrada a Direct3D 11: esta cabecera no incluye cabeceras
// de Windows y solo devuelve la interfaz neutral de gpu/rhi/device.h. Todo
// tipo de D3D11 o DXGI vive en d3d11_device.cpp.
#ifndef AETHER_RENDERING_GPU_D3D11_DEVICE_H
#define AETHER_RENDERING_GPU_D3D11_DEVICE_H

#include "../rhi/device.h"
#include <memory>

namespace aether::rendering::gpu::d3d11 {

enum class Adapter : std::uint8_t {
  hardware_or_warp,  // la GPU del sistema; WARP si no hay una con nivel 11_0
  hardware,          // solo la GPU del sistema
  warp,              // solo WARP (rasterizador por software de Microsoft)
};

struct Options {
  Adapter adapter{Adapter::hardware_or_warp};
  bool debug_layer{};  // capa de depuración de D3D11 (requiere las herramientas gráficas de Windows)
};

// Crea el dispositivo (nivel de funciones 11_0 como mínimo) y sus shaders
// precompilados. Devuelve nullptr con `status` distinto de ok si no puede.
std::unique_ptr<Device> create_device(const Options& options, DeviceStatus& status);

// true si la variable de entorno del proceso está puesta y no es "0". Se lee
// del sistema en cada llamada, no de la copia de la biblioteca de C (cada DLL
// puede tener la suya): así una prueba la cambia para la superficie siguiente.
bool environment_flag(const char* name) noexcept;

// Mensajes que dejó la capa de depuración desde la última llamada (vacío sin
// capa de depuración). Para las pruebas: T6.1 exige cero avisos.
std::vector<std::string> debug_messages(Device& device);

}  // namespace aether::rendering::gpu::d3d11
#endif
