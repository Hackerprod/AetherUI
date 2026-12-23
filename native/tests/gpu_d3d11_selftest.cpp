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
//  - T6.17: en secuencias de cuadros que cambian poco a poco, el repintado
//    parcial deja en una textura propia y en el búfer trasero de la cadena de
//    intercambio la misma imagen que repintar entero, byte a byte, también al
//    cambiar de tamaño, tras un cuadro de la CPU y con otro dispositivo;
//  - el búfer de instancias crece (miles de figuras en un cuadro) y las capas
//    se reutilizan entre cuadros.
//
// Uso: gpu_d3d11_selftest [--warp | --hardware] [--debug] [--dump carpeta]
//                         [--scenes N] [--parciales N] [--no-window] [--filtros]
// --filtros mide además el filtro de fondo en la GPU y en la CPU (gpu_backdrop_timing.h).
// Código de salida 0 si todo pasa, 1 si algo falla, 2 si no hay dispositivo.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../src/rendering/gpu/d3d11/d3d11_device.h"
#include "../src/rendering/gpu/emulator.h"
#include "../src/rendering/gpu/encoder.h"
#include "../src/rendering/gpu/list_damage.h"
#include "../src/rendering/resolved/resolve.h"
#include "../src/rendering/software/software_renderer.h"
#include "gpu_backdrop_timing.h"
#include "gpu_scenes.h"
#include "gpu_sequences.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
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

using Masks = std::vector<std::shared_ptr<const text::GlyphMaskA8>>;

// Con máscaras (escenas de texto), la ruta general de la CPU.
bool cpu(const p::PreparedFrame& frame, std::uint32_t w, std::uint32_t h, float dpi, std::vector<std::uint8_t>& pixels, const Masks* masks = nullptr) {
  FrameStore store;
  if (store.resize({int(w), int(h), dpi}) != FrameStatus::ok) return false;
  if ((masks ? s::render_general(store, frame, *masks) : s::render(store, frame)).status != s::Status::ok) return false;
  std::span<const std::uint8_t> view;
  Viewport v;
  std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) return false;
  pixels.assign(view.begin(), view.end());
  return true;
}

// Con máscaras, el atlas dura entre escenas, como en una aplicación: cada
// lista sube solo lo que el dispositivo todavía no tiene.
bool encode(const p::PreparedFrame& frame, std::uint32_t w, std::uint32_t h, double dpi, g::DrawList& list, const Masks* masks = nullptr,
            g::GlyphAtlas* atlas = nullptr) {
  resolved::Bindings bindings;
  auto r = resolved::resolve(frame, w, h, dpi, &bindings);
  if (!std::holds_alternative<resolved::Frame>(r)) return false;
  const auto& resolved = std::get<resolved::Frame>(r);
  static g::ImageAtlas images;  // como el atlas de glifos, dura entre escenas
  const g::GlyphInputs inputs{masks ? std::span<const Masks::value_type>(*masks)
                                    : std::span<const Masks::value_type>{},
                              masks ? atlas : nullptr, bindings.images, &images};
  return g::encode(resolved, list, inputs).status == g::EncodeStatus::ok;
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

HWND make_window(std::uint32_t w, std::uint32_t h) {
  WNDCLASSW wc{};
  wc.lpfnWndProc = window_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"AetherGpuSelftest";
  RegisterClassW(&wc);
  RECT rc{0, 0, LONG(w), LONG(h)};
  AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowW(wc.lpszClassName, L"AetherUI GPU selftest", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left,
                            rc.bottom - rc.top, nullptr, nullptr, wc.hInstance, nullptr);
  require(hwnd != nullptr, "crear la ventana de prueba");
  if (!hwnd) return nullptr;
  ShowWindow(hwnd, SW_SHOWNOACTIVATE);
  pump();
  return hwnd;
}

// T6.17: repintado parcial contra entero, en una textura propia (el destino
// guarda el cuadro anterior) y en el búfer trasero de una cadena (guarda el de
// hace buffer_age presentaciones).
void partial_repaint_test(const g::d3d11::Options& options, bool window, int frames) {
  g::DeviceStatus status{};
  std::unique_ptr<g::Device> device;
  std::unique_ptr<g::OffscreenTarget> kept, whole;
  std::unique_ptr<g::SwapchainTarget> chain;
  g::GlyphAtlas atlas;
  g::ListDamage of_texture, of_chain;
  std::uint32_t w = scenes::width, h = scenes::height;
  HWND hwnd = window ? make_window(w, h) : nullptr;
  std::size_t compared[2]{}, partial[2]{}, different[2]{}, skipped = 0;
  double painted[2]{};
  scenes::Sequence sequence(4242);
  static g::ImageAtlas images;
  bool have_texture = false;
  for (int f = 0; f < frames; ++f) {
    if (f) sequence.mutate();
    if (f % 60 == 0) {  // dispositivo nuevo, como tras perder el anterior
      chain.reset();
      kept.reset();
      whole.reset();
      device = g::d3d11::create_device(options, status);
      require(device != nullptr, "repintado parcial: crear el dispositivo");
      if (!device) break;
      atlas = g::GlyphAtlas{};
      images = g::ImageAtlas{};
      of_texture.invalidate();
      of_chain.invalidate();
      if (hwnd) chain = device->create_swapchain(hwnd, w, h, status);
    }
    if (f % 25 == 24) {  // otro tamaño
      w = w == scenes::width ? scenes::width - 23 : scenes::width;
      h = h == scenes::height ? scenes::height - 17 : scenes::height;
      if (chain) require(chain->resize(w, h) == g::DeviceStatus::ok, "repintado parcial: cambiar el tamano de la cadena");
    }
    if (!kept || kept->width() != w || kept->height() != h) {
      kept = device->create_offscreen(w, h, status);
      whole = device->create_offscreen(w, h, status);
      have_texture = false;
      require(kept && whole, "repintado parcial: crear las texturas");
      if (!kept || !whole) break;
    }
    if (chain && f % 40 == 30) {  // un cuadro de la CPU en medio
      const std::vector<std::uint8_t> flat(std::size_t(w) * h * 4, 0x80);
      require(device->upload_pixels(*chain, flat.data(), std::size_t(w) * 4) == g::DeviceStatus::ok && chain->present(g::PresentMode::immediate) == g::DeviceStatus::ok,
              "repintado parcial: presentar un cuadro de la CPU");
      of_chain.invalidate();
    }
    auto commands = sequence.frame(float(w), float(h));
    g::DrawList list;
    atlas.begin_frame();
    {
      resolved::Bindings bindings;
      const auto frame = prepare(std::move(commands));
      auto r = resolved::resolve(frame, w, h, 1, &bindings);
      const bool ok = std::holds_alternative<resolved::Frame>(r) &&
                      g::encode(std::get<resolved::Frame>(r), list, g::GlyphInputs{sequence.masks(), &atlas, bindings.images, &images}).status == g::EncodeStatus::ok;
      require(ok, "repintado parcial: codificar el cuadro " + std::to_string(f));
      if (!ok) break;
    }
    std::vector<std::uint8_t> full, now;
    if (device->render(list, *whole) != g::DeviceStatus::ok || whole->read_pixels(full) != g::DeviceStatus::ok) {
      require(false, "repintado parcial: pintar entero el cuadro " + std::to_string(f));
      break;
    }
    pump();
    for (int k = 0; k < (chain ? 2 : 1); ++k) {
      auto& damage = k ? of_chain : of_texture;
      const auto& plan = damage.next(list, k ? chain->buffer_age() : have_texture ? 1u : 0u);
      g::Target& to = k ? static_cast<g::Target&>(*chain) : *kept;
      if (plan.changed.nothing() && (k ? chain->shown() : have_texture)) {
        ++skipped;
        damage.unchanged();
        continue;
      }
      g::DeviceStatus st{};
      if (plan.paint.full) {
        st = device->render(list, to);
      } else {
        g::Cut cut;
        g::cut(list, plan.paint, cut);
        st = device->render_cut(list, cut, to);
        ++partial[k];
        painted[k] += double(plan.paint.pixels) / (double(w) * h);
      }
      const auto read = k ? chain->read_back_buffer(now) : kept->read_pixels(now);
      require(st == g::DeviceStatus::ok && read == g::DeviceStatus::ok, "repintado parcial: pintar el cuadro " + std::to_string(f) + (k ? " en la ventana" : ""));
      ++compared[k];
      if (const auto d = compare(now, full); d.differing) {
        ++different[k];
        require(different[k] > 5, "repintado parcial, cuadro " + std::to_string(f) + (k ? " (ventana)" : " (textura)") + ": " + std::to_string(d.differing) +
                                      " pixeles distintos del entero, max " + std::to_string(d.max) + "/255" + (plan.paint.full ? " (y se pinto entero)" : ""));
        write_bmp("parcial " + std::to_string(f) + (k ? " ventana" : " textura"), now, w, h);
        write_bmp("entero " + std::to_string(f), full, w, h);
      }
      if (k) require(chain->present_region(f % 3 ? g::PresentMode::immediate : g::PresentMode::vsync, plan.changed) == g::DeviceStatus::ok, "repintado parcial: presentar");
      else have_texture = true;
      damage.presented();
    }
    if (options.debug_layer) require(drain(*device).empty(), "repintado parcial: la capa de depuracion avisa");
  }
  for (int k = 0; k < (hwnd ? 2 : 1); ++k) {
    std::printf("repintado parcial en %s: %zu cuadros, %zu parciales (%.1f %% de la ventana de media), %zu distintos del entero\n",
                k ? "la ventana" : "una textura", compared[k], partial[k], partial[k] ? 100 * painted[k] / double(partial[k]) : 0.0, different[k]);
    require(partial[k] > 0, k ? "hay repintados parciales en la ventana" : "hay repintados parciales en la textura");
  }
  std::printf("repintado parcial: %zu cuadros sin nada que cambiar\n", skipped);
  chain.reset();
  kept.reset();
  whole.reset();
  if (hwnd) DestroyWindow(hwnd);
  pump();
}

void swapchain_test(g::Device& device, bool debug) {
  HWND hwnd = make_window(scenes::width, scenes::height);
  if (!hwnd) return;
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
  bool window = true, time_filters = false;
  int partial_frames = 240;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--warp") options.adapter = g::d3d11::Adapter::warp;
    else if (a == "--hardware") options.adapter = g::d3d11::Adapter::hardware;
    else if (a == "--debug") options.debug_layer = true;
    else if (a == "--no-window") window = false;
    else if (a == "--filtros") time_filters = true;
    else if (a == "--dump" && i + 1 < argc) dump_dir = argv[++i];
    else if (a == "--scenes" && i + 1 < argc) random_scenes = std::atoi(argv[++i]);
    else if (a == "--parciales" && i + 1 < argc) partial_frames = std::max(2, std::atoi(argv[++i]));
    else {
      std::printf("uso: %s [--warp | --hardware] [--debug] [--dump carpeta] [--scenes N] [--parciales N] [--no-window] [--filtros]\n", argv[0]);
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
  // Figuras y después texto (T6.5), con un atlas que dura toda la pasada.
  auto all_scenes = scenes::scenes(random_scenes);
  for (auto& t : scenes::text_scenes(random_scenes / 3)) all_scenes.push_back(std::move(t));
  g::GlyphAtlas atlas;
  g::AtlasImage atlas_image;
  std::size_t text_compared = 0, text_differing = 0, atlas_uploads = 0;
  for (auto& scene : all_scenes) {
    const auto frame = prepare(std::move(scene.commands));
    std::vector<std::uint8_t> reference, emulated, painted;
    g::DrawList list;
    const Masks* masks = scene.text ? &scene.masks : nullptr;
    if (!cpu(frame, W, H, scene.dpi, reference, masks) || !encode(frame, W, H, scene.dpi, list, masks, &atlas)) {
      require(false, scene.name + ": la cpu o el codificador la rechazan");
      atlas.clear();  // la lista no se dibuja: la cadena del atlas empieza de nuevo
      continue;
    }
    atlas_uploads += list.atlas_uploads.size();
    emulated = g::emulate(list, atlas_image);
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
    if (scene.text) {
      ++text_compared;
      text_differing += vs_cpu.differing;
    }
    bool ok = true;
    // El texto mezcla cobertura parcial en la etapa fija de mezcla, que
    // redondea a su manera: a 1/255 de la CPU como las figuras con borde
    // suave, aunque la escena sea exacta en la emulación.
    if (scene.exact && !scene.text) ok &= vs_cpu.differing == 0;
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
  std::printf("texto: %zu escenas, %zu pixeles distintos de la cpu; atlas: %zu mascaras subidas, %zu paginas\n", text_compared, text_differing,
              atlas_uploads, std::size_t(atlas.pages()));
  require(text_compared > 0, "hay escenas de texto");

  // T6.10: capas afines sin remuestrear. Solo las pinta la GPU (la CPU las
  // remuestrea antes, en la ruta general): el shader frente a su emulación,
  // que aether.gpu-general compara con la CPU.
  for (auto& scene : scenes::affine_scenes()) {
    const auto frame = prepare(std::move(scene.commands));
    g::DrawList list;
    if (!encode(frame, W, H, scene.dpi, list)) {
      require(false, scene.name + ": el codificador la rechaza");
      continue;
    }
    const auto emulated = g::emulate(list, atlas_image);
    std::vector<std::uint8_t> painted;
    auto* t = target_for(W, H);
    if (!t) break;
    if (device->render(list, *t) != g::DeviceStatus::ok || t->read_pixels(painted) != g::DeviceStatus::ok) {
      require(false, scene.name + ": el dispositivo falla");
      continue;
    }
    const auto d = compare(painted, emulated);
    std::printf("%s: %zu pixeles distintos de la emulacion (max %u/255)\n", scene.name.c_str(), d.differing, d.max);
    require(d.max <= 1, scene.name + ": la gpu se aparta de la emulacion");
    if (d.max > 1) {
      write_bmp(scene.name + " emulacion", emulated, W, H);
      write_bmp(scene.name + " d3d11", painted, W, H);
    }
  }

  // Una lista que no se dibuja rompe la cadena del atlas: el dispositivo
  // rechaza la siguiente (invalid) y, vaciado el atlas, vuelve a ir bien.
  {
    auto text = scenes::text_scenes(0);
    const Masks masks = text[1].masks;
    const auto frame = prepare(std::move(text[1].commands));
    g::DrawList skipped, next, fresh;
    std::vector<std::uint8_t> reference, painted;
    require(cpu(frame, W, H, 1, reference, &masks) && encode(frame, W, H, 1, skipped, &masks, &atlas) && encode(frame, W, H, 1, next, &masks, &atlas),
            "atlas: codificar dos cuadros");
    if (auto* t = target_for(W, H)) {
      require(device->render(next, *t) == g::DeviceStatus::invalid, "atlas: el dispositivo rechaza una lista que salta un cuadro");
      atlas.clear();
      const bool drawn = encode(frame, W, H, 1, fresh, &masks, &atlas) && device->render(fresh, *t) == g::DeviceStatus::ok &&
                         t->read_pixels(painted) == g::DeviceStatus::ok;
      const auto d = drawn ? compare(painted, reference) : Diff{};
      require(drawn && d.over2 == 0 && d.over8 == 0,
              "atlas: tras vaciarlo, como la cpu (" + std::to_string(d.differing) + " pixeles distintos, max " + std::to_string(d.max) + "/255)");
    }
  }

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
      // El mismo cuadro con consultas de tiempo de la GPU, por tipo de shader.
      device->set_gpu_timing(g::GpuTimingMode::per_batch);
      for (int i = 0; i < 8; ++i) device->render(list, *t);
      t->read_pixels(painted);  // espera a que la GPU termine
      g::GpuTiming gt;
      if (device->latest_gpu_timing(gt)) {
        std::printf("20000 figuras, tiempo de gpu: %.2f ms (", gt.total_ms);
        bool first = true;
        for (int k = 0; k < g::gpu_timing_kinds; ++k)
          if (gt.kind_ms[k] >= 0.005) {
            std::printf("%s%s %.2f ms", first ? "" : ", ", g::gpu_timing_kind_name(k), gt.kind_ms[k]);
            first = false;
          }
        std::printf(")\n");
      } else {
        std::printf("20000 figuras, tiempo de gpu: sin medida\n");
      }
      device->set_gpu_timing(g::GpuTimingMode::off);
    }
    if (options.debug_layer) require(drain(*device).empty(), "la capa de depuracion no avisa con 20000 figuras");
  }

  // T6.11: tiempo del filtro de fondo, solo con --filtros (sin GPU de verdad tarda minutos).
  if (time_filters) require(aether::rendering::gpu_backdrop_timing::run(*device), "medir el filtro de fondo");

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
  target.reset();
  partial_repaint_test(options, window, partial_frames);

  if (failures) {
    std::printf("%d fallos\n", failures);
    return 1;
  }
  std::puts("OK");
  return 0;
}
