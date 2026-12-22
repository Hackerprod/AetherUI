// Render propio, Fase 6: demostración del backend Direct3D 11 en una ventana.
//
// Cada cuadro sigue el camino completo del render propio: comandos de pintura
// -> cuadro preparado -> cuadro resuelto -> lista de dibujo de la GPU ->
// Direct3D 11 -> presentación DXGI. La escena se mueve (tarjetas redondeadas,
// trazos, cabeceras con degradado, una capa con opacidad y un recorte con
// scroll) y la ventana se puede
// redimensionar. Al cerrar imprime los tiempos de CPU por cuadro (preparar,
// resolver, codificar, enviar a la GPU y presentar).
//
// Uso: gpu_d3d11_demo [--warp | --hardware] [--immediate] [--frames N] [--detalle] [--perfil]
//   --immediate  presenta sin esperar al vsync (para ver el coste real)
//   --detalle    reparte el tiempo de GPU por tipo de shader con una marca
//                tras cada tanda (las marcas añaden su propio coste)
//   --perfil     tras los cuadros normales, 150 cuadros sin cada tipo de
//                shader presente: lo que baja el tiempo de GPU es lo que
//                cuesta ese tipo (implica --immediate)
//   --frames N   se cierra solo tras N cuadros (por defecto, al cerrar la ventana)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../src/rendering/gpu/d3d11/d3d11_device.h"
#include "../src/rendering/gpu/encoder.h"
#include "../src/rendering/resolved/resolve.h"
#include "gpu_scenes.h"

#include <aether/rendering/preparation/paint_snapshot.hpp>

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace g = aether::rendering::gpu;

namespace {
bool running = true;
bool resized = false;
std::uint32_t client_w = 960, client_h = 600;

LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_SIZE:
      client_w = LOWORD(lp);
      client_h = HIWORD(lp);
      resized = true;
      return 0;
    case WM_CLOSE:
      running = false;
      return 0;
    case WM_KEYDOWN:
      if (wp == VK_ESCAPE) running = false;
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

p::Radii radii(float r) { return {r, r, r, r, r, r, r, r}; }

std::vector<p::Command> scene(float t, float w, float h) {
  std::vector<p::Command> c;
  c.push_back(p::Fill{{0, 0, w, h}, {}, {.11f, .12f, .15f, 1}});
  // Barra superior y lateral.
  c.push_back(p::Fill{{0, 0, w, 48}, {}, {.16f, .18f, .23f, 1}});
  c.push_back(p::Fill{{16, 12, 120, 24}, radii(12), {.35f, .55f, .95f, 1}});
  c.push_back(p::Fill{{0, 48, 200, h - 48}, {}, {.14f, .15f, .19f, 1}});
  // Línea inferior de la barra y separador del lateral: bordes de un solo lado
  // (la caja interior no puede quedar vacía, como en la CPU).
  c.push_back(gpu_scenes::border({0, 0, w, 48}, {0, 0, 1, 0}, {0, 0, AETHER_BORDER_STYLE_SOLID, 0}, {p::Color{}, {}, {.3f, .33f, .4f, 1}, {}}));
  c.push_back(gpu_scenes::border({0, 48, 200, h - 48}, {0, 1, 0, 0}, {0, AETHER_BORDER_STYLE_SOLID, 0, 0}, {p::Color{}, {.3f, .33f, .4f, 1}, {}, {}}));
  for (int i = 0; i < 8; ++i) {
    const bool selected = i == int(t * 0.8f) % 8;
    c.push_back(p::Fill{{12, 64 + i * 40.f, 176, 32}, radii(8), selected ? p::Color{.30f, .45f, .85f, 1} : p::Color{.19f, .21f, .26f, 1}});
  }
  // Rejilla de tarjetas dentro de un recorte con radio y scroll (T6.9); la
  // franja de color de cada tarjeta va en otro recorte con radio, anidado.
  c.push_back(p::PushClip{{216, 64, w - 232, h - 80}, radii(16)});
  c.push_back(p::PushScroll{1, 0, double(std::fmod(t * 40.f, 200.f))});
  const int columns = std::max(1, int((w - 232) / 180));
  for (int i = 0; i < 60; ++i) {
    const float x = 224 + float(i % columns) * 180, y = 72 + float(i / columns) * 130;
    const float hue = std::fmod(i * 0.13f, 1.f);
    c.push_back(p::Fill{{x, y, 168, 118}, radii(10), {.20f, .22f, .28f, 1}});
    c.push_back(p::PushClip{{x, y, 168, 118}, radii(10)});
    // T6.6: la cabecera de cada tarjeta es un degradado lineal que gira.
    p::LinearGradientFill header;
    header.rect = header.gradient_rect = {x, y, 168, 70};
    const float angle = t * .8f + float(i) * .4f;
    header.direction_x = std::cos(angle);
    header.direction_y = std::sin(angle);
    header.stops = {{0, {.4f + .5f * hue, .5f, 1.f - .6f * hue, 1}}, {.6f, {.25f, .2f + .5f * hue, .6f, 1}}, {1, {.95f, .75f, .3f, 1}}};
    c.push_back(std::move(header));
    c.push_back(p::PopClip{});
    c.push_back(p::Stroke{{x + .5f, y + .5f, 167, 117}, radii(10), 1, {1, 1, 1, .12f}});
    c.push_back(p::Fill{{x + 12, y + 84, 100 + 40 * hue, 10}, radii(5), {.8f, .8f, .85f, .6f}});
    // T6.8: una miniatura por tarjeta, la misma imagen escalada (un solo
    // envío al atlas de imágenes para las 60).
    static const auto thumb = gpu_scenes::test_image(32, 24, 7);
    c.push_back(p::Image{{x + 124, y + 80, 36, 27}, {0, 0, 32, 24}, 1, thumb});
  }
  c.push_back(p::PopScroll{});
  c.push_back(p::PopClip{});
  // T6.7: la barra superior proyecta una sombra desenfocada que respira; la
  // sombra no pinta bajo su propia caja, así que va al final.
  c.push_back(p::BoxShadow{{0, 0, w, 48}, {}, {0, 3, 10 + 6 * std::sin(t * 1.5f), 0, {0, 0, 0, .7f}, 0}});
  // Diálogo flotante con opacidad animada.
  const float opacity = .55f + .45f * std::sin(t * 1.7f);
  const float dx = std::sin(t * .9f) * 80;
  c.push_back(p::BeginOpacity{1, 0, opacity});
  c.push_back(p::Fill{{w / 2 - 170 + dx, h / 2 - 100, 340, 200}, radii(18), {.95f, .95f, .97f, 1}});
  c.push_back(p::Stroke{{w / 2 - 170 + dx, h / 2 - 100, 340, 200}, radii(18), 2, {.3f, .45f, .85f, 1}});
  c.push_back(p::Fill{{w / 2 + 40 + dx, h / 2 + 50, 110, 34}, radii(17), {.3f, .45f, .85f, 1}});
  // Muestrario de estilos de borde.
  const int styles[]{AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE,
                     AETHER_BORDER_STYLE_RIDGE, AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET};
  for (int k = 0; k < 7; ++k)
    c.push_back(gpu_scenes::border({w / 2 - 150 + dx + 42 * float(k), h / 2 - 70, 36, 36}, 5, styles[k], {.55f, .6f, .75f, 1}));
  // Y con radios: punteado, discontinuo, doble, groove, ridge, inset y outset.
  const int rounded[]{AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE,
                      AETHER_BORDER_STYLE_RIDGE, AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET};
  for (int k = 0; k < 7; ++k)
    c.push_back(gpu_scenes::with_radii(gpu_scenes::border({w / 2 - 150 + dx + 42 * float(k), h / 2 - 26, 36, 36}, k == 0 ? 4.0f : k == 1 ? 3.0f : 6.0f, rounded[k], {.55f, .6f, .75f, 1}),
                                       k % 2 ? p::Radii{14, 8, 14, 8, 14, 8, 14, 8} : radii(12)));
  c.push_back(p::EndOpacity{1});
  return c;
}

double percentile(std::vector<double> v, double q) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, std::size_t(q * double(v.size())))];
}
}  // namespace

int main(int argc, char** argv) {
  g::d3d11::Options options;
  auto mode = g::PresentMode::vsync;
  long frames_limit = -1;
  bool detail = false, profile = false;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--warp") options.adapter = g::d3d11::Adapter::warp;
    else if (a == "--hardware") options.adapter = g::d3d11::Adapter::hardware;
    else if (a == "--immediate") mode = g::PresentMode::immediate;
    else if (a == "--frames" && i + 1 < argc) frames_limit = std::atol(argv[++i]);
    else if (a == "--detalle") detail = true;
    else if (a == "--perfil") profile = true;
    else {
      std::printf("uso: %s [--warp | --hardware] [--immediate] [--frames N] [--detalle] [--perfil]\n", argv[0]);
      return 2;
    }
  }
  if (profile) {
    mode = g::PresentMode::immediate;
    if (frames_limit < 0) frames_limit = 300;
  }
  g::DeviceStatus status{};
  auto device = g::d3d11::create_device(options, status);
  if (!device) {
    std::printf("no hay dispositivo Direct3D 11: %s\n", g::status_name(status));
    return 2;
  }
  std::printf("dispositivo: %s (%s)\n", device->info().adapter.c_str(), device->info().software ? "software" : "hardware");

  WNDCLASSW wc{};
  wc.lpfnWndProc = window_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.lpszClassName = L"AetherGpuDemo";
  RegisterClassW(&wc);
  RECT rc{0, 0, LONG(client_w), LONG(client_h)};
  AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowW(wc.lpszClassName, L"AetherUI - render propio Direct3D 11", WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT,
                            rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, wc.hInstance, nullptr);
  if (!hwnd) return 2;
  RECT client{};
  GetClientRect(hwnd, &client);
  client_w = std::uint32_t(client.right);
  client_h = std::uint32_t(client.bottom);
  auto chain = device->create_swapchain(hwnd, client_w, client_h, status);
  if (!chain) {
    std::printf("no se pudo crear la cadena de intercambio: %s\n", g::status_name(status));
    return 2;
  }
  std::printf("presentacion: %s, %s\n", chain->model(), mode == g::PresentMode::vsync ? "vsync" : "inmediata");

  using clock = std::chrono::steady_clock;
  const auto start = clock::now();
  std::vector<double> prepare_ms, encode_ms, submit_ms, present_ms, frame_ms, gpu_ms;
  // Tiempo de GPU medido con consultas de tiempo: total y, con --detalle, por tipo de shader.
  device->set_gpu_timing(detail ? g::GpuTimingMode::per_batch : g::GpuTimingMode::frame);
  // --perfil: fases de 150 cuadros, cada una sin un tipo de shader presente.
  constexpr long phase_frames = 150, phase_settle = 20;
  std::size_t variant_count[g::shader_variants]{};
  std::vector<int> phases;  // tipos que se quitan, en orden
  std::size_t phase = 0;
  long phase_start = 0;
  std::vector<double> phase_ms;
  std::vector<std::pair<int, double>> phase_result;
  double kind_sum[g::gpu_timing_kinds]{};
  std::uint64_t last_gpu_frame = 0;
  bool any_gpu = false;
  g::DrawList list;
  g::ImageAtlas image_atlas;
  long frame = 0;
  auto last = clock::now();
  bool phases_built = false;
  while (running && (frames_limit < 0 || frame < frames_limit || (profile && (!phases_built || phase < phases.size())))) {
    if (profile && frame >= frames_limit) {
      if (!phases_built) {
        phases_built = true;
        for (int v = 0; v < g::shader_variants; ++v)
          if (variant_count[v]) phases.push_back(v);
        if (phases.empty()) break;
        phase_start = frame;
        device->set_skip_kinds(1u << phases[0]);
      } else if (frame - phase_start >= phase_frames) {
        phase_result.push_back({phases[phase], percentile(phase_ms, .5)});
        phase_ms.clear();
        if (++phase >= phases.size()) break;
        phase_start = frame;
        device->set_skip_kinds(1u << phases[phase]);
      }
    }
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if (!running) break;
    if (client_w == 0 || client_h == 0) {  // minimizada
      Sleep(16);
      continue;
    }
    if (resized) {
      resized = false;
      if (chain->resize(client_w, client_h) != g::DeviceStatus::ok) {
        std::printf("fallo al cambiar el tamano\n");
        break;
      }
    }
    const float t = std::chrono::duration<float>(clock::now() - start).count();
    const auto t0 = clock::now();
    auto prepared = p::prepare(p::Snapshot{scene(t, float(client_w), float(client_h))});
    if (!std::holds_alternative<p::PreparedFrame>(prepared)) {
      std::printf("la preparacion rechaza la escena\n");
      break;
    }
    resolved::Bindings bindings;
    auto resolved = resolved::resolve(std::get<p::PreparedFrame>(prepared), client_w, client_h, 1.0, &bindings);
    const auto t1 = clock::now();
    if (!std::holds_alternative<resolved::Frame>(resolved)) {
      std::printf("el resolvedor rechaza la escena\n");
      break;
    }
    const auto e = g::encode(std::get<resolved::Frame>(resolved), list, g::GlyphInputs{{}, nullptr, bindings.images, &image_atlas});
    const auto t2 = clock::now();
    if (e.status != g::EncodeStatus::ok) {
      std::printf("la gpu rechaza la escena: %s en el comando %zu\n", resolved::refusal_name(e.refused), std::size_t(e.source));
      break;
    }
    if (!profile || frame < frames_limit) {
      for (auto& n : variant_count) n = 0;
      for (const auto& sh : list.shapes) ++variant_count[g::shader_variant(sh)];
    }
    auto rs = device->render(list, *chain);
    const auto t25 = clock::now();
    if (rs == g::DeviceStatus::ok) rs = chain->present(mode);
    const auto t3 = clock::now();
    if (g::GpuTiming gt; frame > 10 && device->latest_gpu_timing(gt) && (!any_gpu || gt.frame > last_gpu_frame)) {
      any_gpu = true;
      last_gpu_frame = gt.frame;
      if (profile && frame >= frames_limit) {
        if (frame - phase_start >= phase_settle) phase_ms.push_back(gt.total_ms);
      } else {
        gpu_ms.push_back(gt.total_ms);
        for (int k = 0; k < g::gpu_timing_kinds; ++k) kind_sum[k] += gt.kind_ms[k];
      }
    }
    if (rs != g::DeviceStatus::ok) {
      std::printf("fallo al pintar o presentar: %s\n", g::status_name(rs));
      break;
    }
    const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    if (frame > 10 && !(profile && frame >= frames_limit)) {  // sin los primeros cuadros, que crean recursos
      prepare_ms.push_back(ms(t0, t1));
      encode_ms.push_back(ms(t1, t2));
      submit_ms.push_back(ms(t2, t25));
      present_ms.push_back(ms(t25, t3));
      frame_ms.push_back(ms(last, t3));
    }
    last = t3;
    ++frame;
  }
  std::printf("cuadros: %ld, ultima lista: %zu figuras en %zu llamadas\n", frame, list.shapes.size(), std::size_t(list.draw_calls()));
  std::printf("preparar y resolver: mediana %.3f ms, p95 %.3f ms\n", percentile(prepare_ms, .5), percentile(prepare_ms, .95));
  std::printf("codificar para la gpu: mediana %.3f ms, p95 %.3f ms\n", percentile(encode_ms, .5), percentile(encode_ms, .95));
  std::printf("enviar a la gpu: mediana %.3f ms, p95 %.3f ms\n", percentile(submit_ms, .5), percentile(submit_ms, .95));
  std::printf("presentar: mediana %.3f ms, p95 %.3f ms\n", percentile(present_ms, .5), percentile(present_ms, .95));
  if (!gpu_ms.empty()) {
    std::printf("tiempo de gpu por cuadro: mediana %.3f ms, p95 %.3f ms (%zu cuadros medidos)\n", percentile(gpu_ms, .5), percentile(gpu_ms, .95),
                gpu_ms.size());
    for (int k = 0; detail && k < g::gpu_timing_kinds; ++k)
      if (kind_sum[k] > 0) std::printf("  %-26s %.3f ms de media\n", g::gpu_timing_kind_name(k), kind_sum[k] / double(gpu_ms.size()));
  } else {
    std::printf("tiempo de gpu: sin medida (el dispositivo no dio consultas de tiempo)\n");
  }
  std::printf("cuadro completo: mediana %.3f ms, p95 %.3f ms\n", percentile(frame_ms, .5), percentile(frame_ms, .95));
  if (profile && !gpu_ms.empty()) {
    const double whole = percentile(gpu_ms, .5);
    std::printf("perfil (gpu sin cada tipo, %ld cuadros por fase):\n", phase_frames - phase_settle);
    for (const auto& [v, ms] : phase_result)
      std::printf("  sin %-26s %.3f ms (cuesta %.3f ms, %zu figuras)\n", g::gpu_timing_kind_name(v), ms, whole - ms, variant_count[v]);
  }
  chain.reset();
  DestroyWindow(hwnd);
  return 0;
}
