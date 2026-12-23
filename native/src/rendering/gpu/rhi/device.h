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
#include "../list_damage.h"
#include "../../resolved/backend_capabilities.h"
#include <cstddef>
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
  // T6.17: hace cuántas presentaciones se pintó lo que guarda el búfer
  // trasero, para repintar solo lo que cambió desde entonces. 0: no se sabe
  // (cadena nueva o redimensionada, modelo que no lo conserva) y hay que
  // pintarlo entero.
  virtual std::uint32_t buffer_age() const noexcept { return 0; }
  // Como present, diciendo qué parte cambia frente al cuadro que se ve (los
  // rectángulos de daño de T6.2). El búfer tiene que estar entero igualmente.
  virtual DeviceStatus present_region(PresentMode mode, const PaintRegion& changed) {
    (void)changed;
    return present(mode);
  }
  // false si el sistema no llegó a mostrar la última presentación (ventana
  // tapada o minimizada): un cuadro igual tiene que volver a presentarse.
  virtual bool shown() const noexcept { return true; }
  // Copia a memoria el búfer trasero, como OffscreenTarget::read_pixels. Solo
  // para pruebas y para el modo de verificación.
  virtual DeviceStatus read_back_buffer(std::vector<std::uint8_t>& bgra) {
    (void)bgra;
    return DeviceStatus::unsupported;
  }
};

// Tiempo de GPU de un cuadro ya terminado, medido con consultas de tiempo del
// propio API: total del cuadro y reparto por tipo de pixel shader (los catorce de
// DrawList en el orden de gpu_timing_kind_name, los filtros de fondo con todas sus
// pasadas, y la composición de capas y la limpieza en "otros"). Solo para diagnóstico: medir no cambia lo pintado.
inline constexpr int gpu_timing_kinds = 16;
inline constexpr int gpu_timing_backdrop = 14;
struct GpuTiming {
  std::uint64_t frame{};  // número del cuadro (cuenta los render() con medida activa)
  double total_ms{};
  double kind_ms[gpu_timing_kinds]{};
};
inline const char* gpu_timing_kind_name(int k) noexcept {
  static const char* const names[gpu_timing_kinds] = {"relleno",           "borde",            "borde con arco",        "glifo",
                                                      "degradado",         "sombra",           "relleno recortado",     "borde recortado",
                                                      "borde con arco recortado", "glifo recortado", "degradado recortado", "sombra recortada",
                                                      "imagen",            "imagen recortada", "filtro de fondo", "otros"};
  return k >= 0 && k < gpu_timing_kinds ? names[k] : "?";
}

// off: sin consultas. frame: una marca al principio y otra al final del
// cuadro (lo que menos perturba). per_batch: además una marca tras cada tanda,
// para el reparto por tipo; las marcas pueden vaciar el cauce entre tandas y
// cargar a las tandas pequeñas su propio coste.
enum class GpuTimingMode : std::uint8_t { off, frame, per_batch };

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
  // T6.17: repinta solo las cajas de un corte de la lista (gpu::cut) y deja el
  // resto del destino como está. Con un corte vacío solo sube lo nuevo de los
  // atlas, para que la lista siguiente siga a esta.
  virtual DeviceStatus render_cut(const DrawList& list, const Cut& cut, Target& target) {
    (void)list, (void)cut, (void)target;
    return DeviceStatus::unsupported;
  }
  // Copia en el destino una imagen BGRA8 premultiplicada de su mismo tamaño,
  // de arriba abajo, con `stride` bytes por fila. Es para presentar un cuadro
  // que pintó la CPU (T6.16), sin pasar por la lista.
  virtual DeviceStatus upload_pixels(Target& target, const std::uint8_t* bgra, std::size_t stride) {
    (void)target, (void)bgra, (void)stride;
    return DeviceStatus::unsupported;
  }
  // Medida de GPU (desactivada por defecto). Con ella activa, cada render()
  // deja consultas de tiempo que se leen sin esperar unos cuadros después;
  // latest_gpu_timing da la última medida completa, si hay alguna.
  virtual void set_gpu_timing(GpuTimingMode mode) { (void)mode; }
  // Diagnóstico: las figuras de los tipos de pixel shader marcados en la
  // máscara (bit = índice de gpu_timing_kind_name) no se pintan. Sirve para
  // medir lo que cuesta cada tipo quitándolo del cuadro.
  virtual void set_skip_kinds(std::uint32_t mask) { (void)mask; }
  virtual bool latest_gpu_timing(GpuTiming& out) {
    (void)out;
    return false;
  }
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
