// Render propio, Fase 6: autocomprobación del backend Direct3D 11 en Windows.
//
// Pinta las escenas de gpu_scenes.h con el dispositivo real y las compara con
// el backend de CPU (la referencia) y con la emulación del shader:
//  - T6.1: el dispositivo se crea (hardware o WARP), carga los shaders
//    embebidos sin compilador y, con --debug, la capa de depuración no deja
//    avisos ni errores;
//  - T6.4: cada escena dentro de la tolerancia de T6.15 frente a la CPU
//    (bordes enteros: idéntica; resto: nada por encima de 8/255 y como mucho
//    un 0,5 % de píxeles por encima de 2/255);
//  - T6.2: cadena de intercambio sobre una ventana propia, presentación con
//    y sin vsync y cambio de tamaño;
//  - el búfer de instancias crece (miles de figuras en un cuadro) y las capas
//    se reutilizan entre cuadros.
//
// Uso: gpu_d3d11_selftest [--warp | --hardware] [--debug] [--dump carpeta]
//                         [--scenes N] [--no-window]
// Código de salida 0 si todo pasa, 1 si algo falla, 2 si no hay dispositivo.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../src/rendering/gpu/d3d11/d3d11_device.h"
#include "../src/rendering/gpu/emulator.h"
#include "../src/rendering/gpu/encoder.h"
#include "../src/rendering/resolved/resolve.h"
#include "../src/rendering/software/software_renderer.h"
#include "gpu_scenes.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace s = aether::rendering::software;
namespace g = aether::rendering::gpu;
namespace scenes = aether::rendering::gpu_scenes;

namespace {
int failures = 0;
void require(bool ok, const std::string& what) {
  if (!ok) {
    std::printf("FALLO: %s\n", what.c_str());
    ++failures;
  }
}

std::string dump_dir;

// BMP de 32 bits sin compresión, de arriba abajo.
void write_bmp(const std::string& name, const std::vector<std::uint8_t>& bgra, std::uint32_t w, std::uint32_t h) {
  if (dump_dir.empty()) return;
  std::string file = dump_dir + "\\" + name + ".bmp";
  for (auto& c : file)
    if (c == ' ' || c == ':') c = '_';
  FILE* f = std::fopen(file.c_str(), "wb");
  if (!f) return;
  const std::uint32_t data = w * h * 4;
  BITMAPFILEHEADER fh{};
  fh.bfType = 0x4d42;
  fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
  fh.bfSize = fh.bfOffBits + data;
  BITMAPINFOHEADER ih{};
  ih.biSize = sizeof ih;
  ih.biWidth = LONG(w);
  ih.biHeight = -LONG(h);
  ih.biPlanes = 1;
  ih.biBitCount = 32;
  std::fwrite(&fh, sizeof fh, 1, f);
  std::fwrite(&ih, sizeof ih, 1, f);
  std::fwrite(bgra.data(), 1, data, f);
  std::fclose(f);
}

p::PreparedFrame prepare(std::vector<p::Command> commands) {
  auto r = p::prepare(p::Snapshot{std::move(commands)});
  if (!std::holds_alternative<p::PreparedFrame>(r)) {
    std::printf("FALLO: la preparacion rechaza la escena (%d)\n", int(std::get<p::Error>(r).code));
    std::exit(1);
  }
  return std::move(std::get<p::PreparedFrame>(r));
}

bool cpu(const p::PreparedFrame& frame, std::uint32_t w, std::uint32_t h, float dpi, std::vector<std::uint8_t>& pixels) {
  FrameStore store;
  if (store.resize({int(w), int(h), dpi}) != FrameStatus::ok) return false;
  if (s::render(store, frame).status != s::Status::ok) return false;
  std::span<const std::uint8_t> view;
  Viewport v;
  std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) return false;
  pixels.assign(view.begin(), view.end());
  return true;
}

bool encode(const p::PreparedFrame& frame, std::uint32_t w, std::uint32_t h, double dpi, g::DrawList& list) {
  auto r = resolved::resolve(frame, w, h, dpi);
  if (!std::holds_alternative<resolved::Frame>(r)) return false;
  return g::encode(std::get<resolved::Frame>(r), list).status == g::EncodeStatus::ok;
}

struct Diff {
  std::size_t differing{}, over2{}, over8{};
  unsigned max{};
};
Diff compare(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
  Diff d;
  if (a.size() != b.size()) {
    d.over8 = d.differing = a.size() + b.size();
    d.max = 255;
    return d;
  }
  for (std::size_t i = 0; i + 3 < a.size(); i += 4) {
    unsigned m = 0;
    for (int c = 0; c < 4; ++c) m = std::max(m, unsigned(std::abs(int(a[i + c]) - int(b[i + c]))));
    d.max = std::max(d.max, m);
    d.differing += m > 0;
    d.over2 += m > 2;
    d.over8 += m > 8;
  }
  return d;
}

std::vector<std::string> drain(g::Device& device) {
  auto m = g::d3d11::debug_messages(device);
  for (const auto& line : m) std::printf("  capa de depuracion: %s\n", line.c_str());
  return m;
}

LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) { return DefWindowProcW(hwnd, msg, wp, lp); }

void pump() {
  MSG msg;
  while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
}

void swapchain_test(g::Device& device, bool debug) {
  WNDCLASSW wc{};
  wc.lpfnWndProc = window_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"AetherGpuSelftest";
  RegisterClassW(&wc);
  RECT rc{0, 0, LONG(scenes::width), LONG(scenes::height)};
  AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowW(wc.lpszClassName, L"AetherUI GPU selftest", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left,
                            rc.bottom - rc.top, nullptr, nullptr, wc.hInstance, nullptr);
  require(hwnd != nullptr, "crear la ventana de prueba");
  if (!hwnd) return;
  ShowWindow(hwnd, SW_SHOWNOACTIVATE);
  pump();
  g::DeviceStatus status{};
  auto chain = device.create_swapchain(hwnd, scenes::width, scenes::height, status);
  require(chain != nullptr, std::string("crear la cadena de intercambio: ") + g::status_name(status));
  if (chain) {
    std::printf("cadena de intercambio: modelo %s\n", chain->model());
    auto all = scenes::scenes(4);
    g::DrawList list;
    bool encoded = encode(prepare(std::move(all[9].commands)), scenes::width, scenes::height, 1, list);  // capas
    require(encoded, "codificar la escena de la ventana");
    for (int i = 0; encoded && i < 30; ++i) {
      pump();
      require(device.render(list, *chain) == g::DeviceStatus::ok, "pintar en la ventana");
      require(chain->present(i % 2 ? g::PresentMode::immediate : g::PresentMode::vsync) == g::DeviceStatus::ok, "presentar");
    }
    const std::uint32_t w2 = 320, h2 = 200;
    SetWindowPos(hwnd, nullptr, 0, 0, LONG(w2) + 16, LONG(h2) + 39, SWP_NOMOVE | SWP_NOZORDER);
    pump();
    require(chain->resize(w2, h2) == g::DeviceStatus::ok && chain->width() == w2 && chain->height() == h2, "cambiar el tamano de la cadena");
    g::DrawList big;
    auto commands = std::vector<p::Command>{p::Fill{{0, 0, float(w2), float(h2)}, {}, {.2f, .2f, .25f, 1}},
                                            p::Fill{{20.5f, 20.5f, 280, 160}, scenes::radii(16), {.9f, .6f, .2f, 1}}};
    require(encode(prepare(std::move(commands)), w2, h2, 1, big), "codificar tras el cambio de tamano");
    require(device.render(list, *chain) == g::DeviceStatus::invalid, "rechaza una lista del tamano anterior");
    for (int i = 0; i < 10; ++i) {
      pump();
      require(device.render(big, *chain) == g::DeviceStatus::ok && chain->present(g::PresentMode::vsync) == g::DeviceStatus::ok,
              "pintar y presentar tras el cambio de tamano");
    }
  }
  if (debug) require(drain(device).empty(), "la capa de depuracion no avisa en la presentacion");
  chain.reset();
  DestroyWindow(hwnd);
  pump();
}
}  // namespace

int main(int argc, char** argv) {
  g::d3d11::Options options;
  int random_scenes = 60;
  bool window = true;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--warp") options.adapter = g::d3d11::Adapter::warp;
    else if (a == "--hardware") options.adapter = g::d3d11::Adapter::hardware;
    else if (a == "--debug") options.debug_layer = true;
    else if (a == "--no-window") window = false;
    else if (a == "--dump" && i + 1 < argc) dump_dir = argv[++i];
    else if (a == "--scenes" && i + 1 < argc) random_scenes = std::atoi(argv[++i]);
    else {
      std::printf("uso: %s [--warp | --hardware] [--debug] [--dump carpeta] [--scenes N] [--no-window]\n", argv[0]);
      return 2;
    }
  }
  if (!dump_dir.empty()) CreateDirectoryA(dump_dir.c_str(), nullptr);

  g::DeviceStatus status{};
  auto device = g::d3d11::create_device(options, status);
  if (!device && options.debug_layer) {
    std::printf("sin capa de depuracion (%s): instala las Graphics Tools de Windows para usar --debug\n", g::status_name(status));
    return 2;
  }
  if (!device) {
    std::printf("no hay dispositivo Direct3D 11 de nivel 11_0: %s\n", g::status_name(status));
    return 2;
  }
  const auto& info = device->info();
  std::printf("dispositivo: %s, %s, nivel 0x%x, %s, proveedor 0x%04x dispositivo 0x%04x, %llu MB de video\n", info.api.c_str(), info.adapter.c_str(),
              unsigned(info.feature_level), info.software ? "software (WARP)" : "hardware", unsigned(info.vendor_id), unsigned(info.device_id),
              static_cast<unsigned long long>(info.dedicated_video_memory >> 20));
  require(device->capabilities() == g::gpu_capabilities, "el dispositivo publica las capacidades del codificador");

  const std::uint32_t W = scenes::width, H = scenes::height;
  std::unique_ptr<g::OffscreenTarget> target;
  const auto target_for = [&](std::uint32_t w, std::uint32_t h) -> g::OffscreenTarget* {
    if (!target || target->width() != w || target->height() != h) target = device->create_offscreen(w, h, status);
    require(target != nullptr, std::string("crear el destino fuera de pantalla: ") + g::status_name(status));
    return target.get();
  };

  std::size_t compared = 0, gpu_cpu_differing = 0, gpu_emu_differing = 0, pixels = 0;
  unsigned gpu_cpu_max = 0, gpu_emu_max = 0;
  double gpu_ms = 0;
  for (auto& scene : scenes::scenes(random_scenes)) {
    const auto frame = prepare(std::move(scene.commands));
    std::vector<std::uint8_t> reference, emulated, painted;
    g::DrawList list;
    if (!cpu(frame, W, H, scene.dpi, reference) || !encode(frame, W, H, scene.dpi, list)) {
      require(false, scene.name + ": la cpu o el codificador la rechazan");
      continue;
    }
    emulated = g::emulate(list);
    auto* t = target_for(W, H);
    if (!t) break;
    const auto start = std::chrono::steady_clock::now();
    const auto rs = device->render(list, *t);
    const auto ps = t->read_pixels(painted);
    gpu_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (rs != g::DeviceStatus::ok || ps != g::DeviceStatus::ok) {
      require(false, scene.name + ": el dispositivo falla (" + g::status_name(rs) + ", " + g::status_name(ps) + ")");
      continue;
    }
    const auto vs_cpu = compare(painted, reference);
    const auto vs_emu = compare(painted, emulated);
    ++compared;
    pixels += std::size_t(W) * H;
    gpu_cpu_differing += vs_cpu.differing;
    gpu_emu_differing += vs_emu.differing;
    gpu_cpu_max = std::max(gpu_cpu_max, vs_cpu.max);
    gpu_emu_max = std::max(gpu_emu_max, vs_emu.max);
    bool ok = true;
    if (scene.exact) ok &= vs_cpu.differing == 0;
    ok &= vs_cpu.over8 == 0 && vs_cpu.over2 * 200 <= std::size_t(W) * H;
    require(ok, scene.name + ": " + std::to_string(vs_cpu.differing) + " pixeles distintos de la cpu, " + std::to_string(vs_cpu.over2) + " > 2/255, max " +
                    std::to_string(vs_cpu.max) + "/255");
    if (!ok) {
      write_bmp(scene.name + " cpu", reference, W, H);
      write_bmp(scene.name + " d3d11", painted, W, H);
    }
    if (options.debug_layer) require(drain(*device).empty(), scene.name + ": la capa de depuracion avisa");
  }
  std::printf("escenas: %zu, pixeles distintos de la cpu %zu de %zu (max %u/255), distintos de la emulacion %zu (max %u/255), %.2f ms por escena con lectura\n",
              compared, gpu_cpu_differing, pixels, gpu_cpu_max, gpu_emu_differing, gpu_emu_max, compared ? gpu_ms / double(compared) : 0.0);

  // El búfer de instancias crece: 20000 figuras en un cuadro de 1024x768,
  // comparadas con la emulación (mismo shader, misma aritmética).
  {
    const std::uint32_t w = 1024, h = 768;
    std::vector<p::Command> cmds{p::Fill{{0, 0, float(w), float(h)}, {}, {1, 1, 1, 1}}};
    scenes::Random rnd;
    for (int i = 0; i < 20000; ++i) {
      const float x = rnd.range(0, float(w)), y = rnd.range(0, float(h));
      if (i % 3) cmds.push_back(p::Fill{{x, y, 9.5f, 7.25f}, scenes::radii(2), rnd.color()});
      else cmds.push_back(p::Stroke{{x, y, 12, 8}, {}, 1.5f, rnd.color()});
    }
    const auto frame = prepare(std::move(cmds));
    g::DrawList list;
    std::vector<std::uint8_t> reference, painted;
    // La CPU rechaza este cuadro por su presupuesto de trabajo (muestras de
    // esquina), así que la referencia es la emulación del shader, que las
    // escenas de arriba ya comparan con la CPU.
    require(encode(frame, w, h, 1, list), "codificar 20000 figuras");
    reference = g::emulate(list);
    if (auto* t = target_for(w, h)) {
      require(device->render(list, *t) == g::DeviceStatus::ok && t->read_pixels(painted) == g::DeviceStatus::ok, "pintar 20000 figuras");
      const auto d = compare(painted, reference);
      require(d.over2 == 0, "20000 figuras iguales a la emulacion salvo redondeo (max " + std::to_string(d.max) + ")");
      // Tiempo de GPU por cuadro, sin la lectura: se mide forzando la espera con una lectura de 1 cuadro cada 20.
      const auto start = std::chrono::steady_clock::now();
      for (int i = 0; i < 20; ++i) device->render(list, *t);
      t->read_pixels(painted);
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
      std::printf("20000 figuras a 1024x768: %.2f ms por cuadro (media de 20, %zu llamadas de dibujo)\n", ms / 20, list.draw_calls());
    }
    if (options.debug_layer) require(drain(*device).empty(), "la capa de depuracion no avisa con 20000 figuras");
  }

  // Lista vacía y tamaño equivocado.
  {
    g::DrawList empty;
    empty.width = W;
    empty.height = H;
    std::vector<std::uint8_t> painted;
    auto* t = target_for(W, H);
    require(t && device->render(empty, *t) == g::DeviceStatus::ok && t->read_pixels(painted) == g::DeviceStatus::ok &&
                std::all_of(painted.begin(), painted.end(), [](std::uint8_t b) { return b == 0; }),
            "una lista vacia deja el destino transparente");
    empty.width = W + 1;
    require(t && device->render(empty, *t) == g::DeviceStatus::invalid, "rechaza una lista de otro tamano");
  }

  if (window) swapchain_test(*device, options.debug_layer);

  if (failures) {
    std::printf("%d fallos\n", failures);
    return 1;
  }
  std::puts("OK");
  return 0;
}
