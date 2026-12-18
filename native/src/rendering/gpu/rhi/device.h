// Capa de dispositivo del backend GPU (T6.1): lo que el render propio pide a
// una GPU, sin tipos de ningún API gráfico.
//
// Un dispositivo pinta una gpu::DrawList en un destino: una textura fuera de
// pantalla (pruebas y capturas) o la cadena de presentación de una ventana
// (T6.2). Direct3D 11 la implementa en gpu/d3d11/; Vulkan lo hará después con
// la misma interfaz. Fuera de gpu/d3d11/ no aparece ningún tipo de Direct3D.
#ifndef AETHER_RENDERING_GPU_RHI_DEVICE_H
#define AETHER_RENDERING_GPU_RHI_DEVICE_H

#include "../draw_list.h"
#include "../../resolved/backend_capabilities.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aether::rendering::gpu {

enum class DeviceStatus : std::uint8_t {
  ok,
  invalid,        // la lista no corresponde al destino o trae datos imposibles
  unsupported,    // la GPU no llega a lo mínimo (nivel de funciones, formato)
  out_of_memory,
  device_lost,    // el controlador se reinició o se quitó la GPU: hay que crear otro dispositivo
  failed,         // cualquier otro error del API, con su código en DeviceInfo::last_error
};
const char* status_name(DeviceStatus s) noexcept;

struct DeviceInfo {
  std::string api;              // "Direct3D 11"
  std::string adapter;          // nombre del adaptador, en UTF-8
  std::uint32_t feature_level{}; // 0xb000 = 11_0
  bool software{};              // WARP u otro rasterizador por software
  std::uint32_t vendor_id{}, device_id{};
  std::uint64_t dedicated_video_memory{};
  std::uint32_t last_error{};   // último HRESULT u otro código del API
};

// Destino de pintado. Lo crea el dispositivo y solo vale con él.
class Target {
 public:
  virtual ~Target() = default;
  virtual std::uint32_t width() const noexcept = 0;
  virtual std::uint32_t height() const noexcept = 0;
};

// Textura fuera de pantalla. read_pixels copia a memoria BGRA8 premultiplicada,
// de arriba abajo, width*height*4 bytes: es para pruebas y capturas, nunca para
// el camino de presentación.
class OffscreenTarget : public Target {
 public:
  virtual DeviceStatus read_pixels(std::vector<std::uint8_t>& bgra) = 0;
};

enum class PresentMode : std::uint8_t { vsync, immediate };

// Cadena de presentación de una ventana (T6.2): se pinta en su búfer trasero y
// present() la muestra, sin copias por la CPU.
class SwapchainTarget : public Target {
 public:
  virtual DeviceStatus resize(std::uint32_t width, std::uint32_t height) = 0;
  virtual DeviceStatus present(PresentMode mode) = 0;
  // Modelo de presentación que se consiguió ("flip-discard", "flip-sequential" o "discard").
  virtual const char* model() const noexcept = 0;
};

class Device {
 public:
  virtual ~Device() = default;
  virtual resolved::BackendCapabilities capabilities() const noexcept = 0;
  virtual const DeviceInfo& info() const noexcept = 0;
  virtual std::unique_ptr<OffscreenTarget> create_offscreen(std::uint32_t width, std::uint32_t height, DeviceStatus& status) = 0;
  // `native_window` es el manejador de ventana del sistema (HWND en Windows).
  virtual std::unique_ptr<SwapchainTarget> create_swapchain(void* native_window, std::uint32_t width, std::uint32_t height,
                                                            DeviceStatus& status) = 0;
  // Limpia el destino a transparente y pinta la lista. El tamaño de la lista
  // tiene que ser el del destino.
  virtual DeviceStatus render(const DrawList& list, Target& target) = 0;
};

inline const char* status_name(DeviceStatus s) noexcept {
  switch (s) {
    case DeviceStatus::ok: return "ok";
    case DeviceStatus::invalid: return "invalid";
    case DeviceStatus::unsupported: return "unsupported";
    case DeviceStatus::out_of_memory: return "out_of_memory";
    case DeviceStatus::device_lost: return "device_lost";
    case DeviceStatus::failed: return "failed";
  }
  return "?";
}

}  // namespace aether::rendering::gpu
#endif
