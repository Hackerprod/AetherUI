// Render propio, T6.16: comprobación en Windows de la superficie con GPU por
// la ABI pública (libaether_core / aether_core.dll), en una ventana real.
//
//   gpu_surface_check.exe DejaVuSans.ttf DejaVuSans-Bold.ttf [--warp] [--vsync] [--frames N] [--mostrar S] [--parcial]
//
//  1. ABI 0.54, tamaño del informe y argumentos inválidos.
//  2. Las páginas de tests/gpu_pages.h, a escala 1, 1,25, 1,5 y 2, las pinta
//     la GPU (camino GPU, sin rechazo).
//  3. Una sombra con radio bajo un recorte con radio cae a la CPU con su
//     motivo y su comando, y el cuadro siguiente sin ella vuelve a la GPU.
//  4. CPU_ONLY pinta todo por la CPU; cambiar de tamaño sigue pintando.
//  5. Tiempo por cuadro (pintar y presentar, medido en la CPU) por la GPU y
//     por la CPU, con --frames cuadros (60 por defecto): la página de tarjetas
//     y un panel grande con 40 tarjetas a 1920x1080 y a 4K (3840x2160), sin
//     y con una miniatura (background-image) en cada tarjeta, con
//     un cuadro distinto cada vez ("cambiando") y con el mismo ("sin cambios",
//     que la GPU no repinta ni presenta).
//  6. T6.17, repintado parcial: con AETHER_DAMAGE_VERIFY, cada cuadro parcial
//     se compara en la propia ventana con el mismo cuadro repintado entero (si
//     no fuera igual, lo pintaría la CPU y la comprobación fallaría), pasando
//     por cambios pequeños, medianos y totales, cambios de tamaño y cuadros de
//     la CPU. Y el tiempo de un cambio pequeño (una cifra), uno mediano (varias
//     tarjetas) y uno total (el fondo), en la página de tarjetas y en el panel
//     de 40 a 1920x1080 y a 4K: la GPU con repintado parcial, la GPU repintando
//     entero (AETHER_GPU_FULL_REPAINT) y la CPU. Con --parcial, solo esto.
// Con --mostrar S, deja S segundos en pantalla la página de tarjetas pintada
// por la GPU y luego la sombra bajo recorte pintada por la CPU, para mirarlas.
// La igualdad de los píxeles con la CPU la comprueban aether.gpu-general (en
// Linux, con la emulación del shader) y gpu_d3d11_selftest (en la GPU).
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aether/aether.h>
#include <aether/aether_gpu_surface.h>
#include <aether/aether_text_host.h>
#include "gpu_pages.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <string>
#include <vector>

static int failures = 0, checks = 0;
#define EXPECT(x) do { ++checks; if (!(x)) { ++failures; std::fprintf(stderr, "FALLO linea %d: %s\n", __LINE__, #x); } } while (0)

static std::vector<unsigned char> slurp(const char* path) {
  std::ifstream f(path, std::ios::binary);
  if (!f.good()) {
    std::fprintf(stderr, "no se puede leer %s\n", path);
    std::exit(2);
  }
  return {std::istreambuf_iterator<char>(f), {}};
}

static void pump() {
  MSG msg;
  while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
}

// Sin esto Windows recorta la ventana al tamaño de la pantalla (y con DPI
// virtualizado, al de la pantalla escalada): el panel de 1920x1080 o de 4K
// se presentaría estirado sobre una ventana más pequeña.
static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_GETMINMAXINFO) {
    auto* info = reinterpret_cast<MINMAXINFO*>(lp);
    info->ptMaxTrackSize.x = info->ptMaxSize.x = 16384;
    info->ptMaxTrackSize.y = info->ptMaxSize.y = 16384;
    return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

static HWND make_window(int w, int h) {
  WNDCLASSW wc{};
  wc.lpfnWndProc = window_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"AetherGpuSurfaceCheck";
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  RegisterClassW(&wc);
  RECT rc{0, 0, w, h};
  AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowW(wc.lpszClassName, L"AetherUI - superficie con GPU", WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT,
                            CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, wc.hInstance, nullptr);
  ShowWindow(hwnd, SW_SHOW);
  UpdateWindow(hwnd);
  pump();
  return hwnd;
}

// La cadena de presentación es del tamaño del cuadro: la ventana se ajusta a él.
// Pone el área de cliente en w x h píxeles y dice si lo consiguió.
static bool set_client(HWND hwnd, int w, int h) {
  RECT rc{0, 0, w, h};
  AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
  SetWindowPos(hwnd, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER);
  pump();
  RECT client{};
  GetClientRect(hwnd, &client);
  if (client.right != w || client.bottom != h) {
    std::printf("aviso: la ventana quedó de %ldx%ld en vez de %dx%d\n", client.right, client.bottom, w, h);
    return false;
  }
  return true;
}

static aether_gpu_surface_report_t report_with(aether_surface_render_report_t* inner) {
  aether_gpu_surface_report_t r;
  std::memset(&r, 0xa5, sizeof(r));
  r.size = uint32_t(sizeof(r));
  r.render = inner;
  return r;
}

static const char* path_name(uint32_t p) {
  return p == AETHER_GPU_SURFACE_PATH_GPU ? "GPU" : p == AETHER_GPU_SURFACE_PATH_CPU ? "CPU" : "ninguno";
}

// Vuelve a pintar el mismo cuadro durante `seconds`, como el bucle de una
// aplicación, para poder mirarlo (o capturarlo) en pantalla.
static void hold(int seconds, const char* what, aether_gpu_surface_t surface, aether_display_list_t list, aether_text_host_t host) {
  if (seconds <= 0) return;
  std::printf("en pantalla: %s\n", what);
  std::fflush(stdout);
  const auto end = GetTickCount64() + ULONGLONG(seconds) * 1000;
  while (GetTickCount64() < end) {
    auto rep = report_with(nullptr);
    aether_gpu_surface_render(surface, list, host, nullptr, 0, &rep);
    pump();
    Sleep(15);
  }
}

static double median(std::vector<double> v) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[v.size() / 2];
}

constexpr int gpu_strip_width = 3000;
static void partial_repaint(HWND hwnd, aether_text_host_t host, uint32_t extra, int frames) {
  const std::string big_html = gpu_pages::big_cards_html();
  gpu_pages::Variants small(host, gpu_pages::cards_html, gpu_pages::cards_css, 640, 240, "12.480", "12.486", 1);
  gpu_pages::Variants big(host, big_html, gpu_pages::big_cards_css, 1920, 1080, ">1000<", ">1006<", 14);
  // Un cuadro que la GPU no pinta: una imagen más ancha que una página del atlas.
  aether_image_store_t strip = nullptr;
  EXPECT(aether_image_store_create(&strip) == AETHER_OK);
  const std::vector<uint8_t> grey(std::size_t(gpu_strip_width) * 4 * 4, 0xff);
  GPU_PAGES_OK(aether_image_store_add_pixels(strip, "banda.png", gpu_strip_width, 4, grey.data(), std::size_t(gpu_strip_width) * 4));
  gpu_pages::Scene by_cpu;
  gpu_pages::build(by_cpu, host, "<html><body><div class='band'></div><p>Por la CPU</p></body></html>",
                   "html{font-family:sans-serif;font-size:14px;line-height:20px}body{background-color:#fff}"
                   ".band{width:3000px;height:4px;background-image:url('banda.png');background-repeat:no-repeat}",
                   640, 240, strip);

  // Verificación.
  {
    SetEnvironmentVariableA("AETHER_DAMAGE_VERIFY", "1");
    set_client(hwnd, 640, 240);
    aether_gpu_surface_t surface = nullptr;
    EXPECT(aether_gpu_surface_create(hwnd, 640, 240, 4, extra, &surface) == AETHER_OK && surface);
    // Escena de cada cuadro: 0 a 3 las versiones, 4 la que pinta la CPU, 5
    // cambia de tamaño y pinta la 0.
    const int order[] = {0, 1, 0, 1, 1, 2, 0, 3, 0, 2, 1, 4, 0, 1, 2, 5, 1, 0, 0, 5, 2, 1, 0, 4, 4, 1, 0, 3, 3, 2, 1, 0};
    int width = 640;
    unsigned painted = 0;
    for (int k = 0; surface && k < int(std::size(order)); ++k) {
      const int v = order[k];
      if (v == 5) {
        width = width == 640 ? 600 : 640;
        set_client(hwnd, width, 240);
        EXPECT(aether_gpu_surface_resize(surface, width, 240) == AETHER_OK);
      }
      auto rep = report_with(nullptr);
      const auto st = aether_gpu_surface_render(surface, v == 4 ? by_cpu.list : small.scenes[v == 5 ? 0 : v].list, host, strip, 0, &rep);
      EXPECT(st == AETHER_OK);
      EXPECT(rep.path == (v == 4 ? AETHER_GPU_SURFACE_PATH_CPU : AETHER_GPU_SURFACE_PATH_GPU));
      painted += rep.path == AETHER_GPU_SURFACE_PATH_GPU;
      pump();
    }
    EXPECT(aether_gpu_surface_destroy(surface) == AETHER_OK);
    set_client(hwnd, 1920, 1080);
    surface = nullptr;
    EXPECT(aether_gpu_surface_create(hwnd, 1920, 1080, 4, extra, &surface) == AETHER_OK && surface);
    for (const int v : {0, 1, 0, 1, 2, 0, 1, 3, 2, 1, 0, 1}) {
      if (!surface) break;
      auto rep = report_with(nullptr);
      EXPECT(aether_gpu_surface_render(surface, big.scenes[v].list, host, nullptr, 0, &rep) == AETHER_OK);
      EXPECT(rep.path == AETHER_GPU_SURFACE_PATH_GPU);
      painted += rep.path == AETHER_GPU_SURFACE_PATH_GPU;
      pump();
    }
    EXPECT(aether_gpu_surface_destroy(surface) == AETHER_OK);
    SetEnvironmentVariableA("AETHER_DAMAGE_VERIFY", nullptr);
    std::printf("repintado parcial: %u cuadros de la GPU comprobados contra el repintado entero\n", painted);
  }

  // Tiempos.
  struct Timed { const char* name; const gpu_pages::Variants* v; int w, h; uint32_t quarters; };
  const Timed timed[] = {{"tarjetas 640x240", &small, 640, 240, 4},
                         {"panel de 40 tarjetas 1920x1080", &big, 1920, 1080, 4},
                         {"panel de 40 tarjetas 4K", &big, 1920, 1080, 8}};
  const char* const changes[] = {"", "pequeño", "mediano", "total"};
  struct Mode { const char* name; uint32_t flags; bool full; };
  const Mode modes[] = {{"GPU parcial", 0, false}, {"GPU entero", 0, true}, {"CPU", AETHER_GPU_SURFACE_CPU_ONLY, false}};
  for (const auto& page : timed) {
    const int pw = int((page.w * page.quarters + 2) / 4), ph = int((page.h * page.quarters + 2) / 4);
    EXPECT(set_client(hwnd, pw, ph));
    for (int change = 1; change < gpu_pages::Variants::count; ++change)
      for (const auto& mode : modes) {
        SetEnvironmentVariableA("AETHER_GPU_FULL_REPAINT", mode.full ? "1" : nullptr);
        aether_gpu_surface_t surface = nullptr;
        EXPECT(aether_gpu_surface_create(hwnd, page.w, page.h, page.quarters, extra | mode.flags, &surface) == AETHER_OK);
        if (!surface) continue;
        std::vector<double> ms;
        for (int f = 0; f < frames + 5; ++f) {
          auto rep = report_with(nullptr);
          const auto t0 = std::chrono::steady_clock::now();
          const auto st = aether_gpu_surface_render(surface, page.v->scenes[f % 2 ? change : 0].list, host, nullptr, 0, &rep);
          const auto t1 = std::chrono::steady_clock::now();
          EXPECT(st == AETHER_OK && rep.path == (mode.flags ? AETHER_GPU_SURFACE_PATH_CPU : AETHER_GPU_SURFACE_PATH_GPU));
          if (f >= 5) ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
          pump();
        }
        EXPECT(aether_gpu_surface_destroy(surface) == AETHER_OK);
        std::sort(ms.begin(), ms.end());
        std::printf("%s, cambio %s, %s: mediana %.3f ms, p95 %.3f ms (%zu cuadros)\n", page.name, changes[change], mode.name, median(ms),
                    ms[std::min(ms.size() - 1, ms.size() * 95 / 100)], ms.size());
        std::fflush(stdout);
      }
  }
  SetEnvironmentVariableA("AETHER_GPU_FULL_REPAINT", nullptr);
  aether_image_store_destroy(strip);
}

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "uso: gpu_surface_check DejaVuSans.ttf DejaVuSans-Bold.ttf [--warp] [--vsync] [--frames N] [--mostrar S] [--parcial]\n");
    return 2;
  }
  // Píxeles reales: sin esto, con la pantalla escalada, Windows virtualiza
  // las coordenadas y la ventana no llega al tamaño pedido.
  SetProcessDPIAware();
  uint32_t extra = 0;
  int frames = 60;
  int hold_seconds = 0;
  bool only_partial = false;
  for (int i = 3; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--warp")) extra |= AETHER_GPU_SURFACE_WARP;
    else if (!std::strcmp(argv[i], "--vsync")) extra |= AETHER_GPU_SURFACE_VSYNC;
    else if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) frames = std::max(1, std::atoi(argv[++i]));
    else if (!std::strcmp(argv[i], "--parcial")) only_partial = true;
    else if (!std::strcmp(argv[i], "--mostrar") && i + 1 < argc) hold_seconds = std::max(0, std::atoi(argv[++i]));
  }
  const auto regular = slurp(argv[1]);
  const auto bold = slurp(argv[2]);
  aether_text_host_t host = nullptr;
  GPU_PAGES_OK(aether_text_host_create(&host));
  GPU_PAGES_OK(aether_text_host_add_font(host, "DejaVu Sans", 400, regular.data(), regular.size()));
  GPU_PAGES_OK(aether_text_host_add_font(host, "DejaVu Sans", 700, bold.data(), bold.size()));
  GPU_PAGES_OK(aether_text_host_add_alias(host, "sans-serif", "DejaVu Sans"));

  // 1. Contrato.
  const uint32_t version = aether_abi_version();
  std::printf("ABI del núcleo: %u.%u.%u\n", unsigned(AETHER_ABI_VERSION_GET_MAJOR(version)), unsigned(AETHER_ABI_VERSION_GET_MINOR(version)), unsigned(AETHER_ABI_VERSION_GET_PATCH(version)));
  EXPECT(version == AETHER_ABI_VERSION_CURRENT);
  EXPECT(aether_gpu_surface_report_size() == sizeof(aether_gpu_surface_report_t));
  HWND hwnd = make_window(640, 360);
  EXPECT(hwnd != nullptr);
  const auto finish = [&] {
    DestroyWindow(hwnd);
    aether_text_host_destroy(host);
    if (failures) {
      std::printf("FALLO: %d de %d comprobaciones\n", failures, checks);
      return 1;
    }
    std::printf("OK: %d comprobaciones\n", checks);
    return 0;
  };
  if (only_partial) {
    partial_repaint(hwnd, host, extra, frames);
    return finish();
  }
  aether_gpu_surface_t s = nullptr;
  EXPECT(aether_gpu_surface_create(hwnd, 640, 360, 4, 0, nullptr) == AETHER_ERROR_NULL_ARG);
  EXPECT(aether_gpu_surface_create(nullptr, 640, 360, 4, 0, &s) == AETHER_ERROR_NULL_ARG && !s);
  EXPECT(aether_gpu_surface_create(hwnd, 640, 360, 3, 0, &s) == AETHER_ERROR_INVALID_ARGUMENT && !s);
  EXPECT(aether_gpu_surface_create(hwnd, 640, 360, 4, 64, &s) == AETHER_ERROR_INVALID_ARGUMENT && !s);
  EXPECT(aether_gpu_surface_destroy(nullptr) == AETHER_OK);

  // 2. Páginas por la GPU, a cada escala.
  for (const uint32_t quarters : {4u, 5u, 6u, 8u})
    for (const auto& page : gpu_pages::pages) {
      const int w = int((page.w * quarters + 2) / 4), h = int((page.h * quarters + 2) / 4);
      set_client(hwnd, w, h);
      aether_gpu_surface_t surface = nullptr;
      const auto created = aether_gpu_surface_create(hwnd, page.w, page.h, quarters, extra, &surface);
      EXPECT(created == AETHER_OK && surface);
      if (created != AETHER_OK) continue;
      gpu_pages::Scene scene;
      gpu_pages::build(scene, host, page.html, page.css, page.w, page.h);
      aether_surface_render_report_t inner;
      std::memset(&inner, 0, sizeof(inner));
      inner.size = uint32_t(sizeof(inner));
      auto rep = report_with(&inner);
      const auto st = aether_gpu_surface_render(surface, scene.list, host, nullptr, 0, &rep);
      std::printf("%s a escala %.2f: estado %d, camino %s, rechazo %u en el comando %d, %u comandos, %u glifos\n", page.name,
                  quarters / 4.0, int(st), path_name(rep.path), rep.gpu_refusal, rep.gpu_refused_index, inner.commands, inner.glyphs);
      EXPECT(st == AETHER_OK);
      EXPECT(rep.path == AETHER_GPU_SURFACE_PATH_GPU && rep.gpu_refusal == AETHER_GPU_REFUSAL_NONE && rep.gpu_refused_index == -1);
      EXPECT(rep.gpu_frames == 1 && rep.cpu_frames == 0);
      pump();
      if (quarters == 4 && &page == &gpu_pages::pages[0]) hold(hold_seconds, "tarjetas por la GPU", surface, scene.list, host);
      EXPECT(aether_gpu_surface_destroy(surface) == AETHER_OK);
    }

  // 3. Una imagen más ancha que una página del atlas: por la CPU; el siguiente
  // cuadro vuelve a la GPU.
  {
    set_client(hwnd, 260, 140);
    EXPECT(aether_gpu_surface_create(hwnd, 260, 140, 4, extra, &s) == AETHER_OK);
    aether_image_store_t wide = nullptr;
    EXPECT(aether_image_store_create(&wide) == AETHER_OK);
    gpu_pages::add_wide(wide);
    gpu_pages::Scene rounded;
    gpu_pages::build(rounded, host, gpu_pages::fallback_html, gpu_pages::fallback_css, 260, 140, wide);
    auto rep = report_with(nullptr);
    EXPECT(aether_gpu_surface_render(s, rounded.list, host, wide, 0, &rep) == AETHER_OK);
    std::printf("imagen de %d px: camino %s, rechazo %u en el comando %d\n", gpu_pages::wide_width, path_name(rep.path), rep.gpu_refusal,
                rep.gpu_refused_index);
    EXPECT(rep.path == AETHER_GPU_SURFACE_PATH_CPU && rep.gpu_refusal == AETHER_GPU_REFUSAL_LIMIT && rep.gpu_refused_index >= 0);
    EXPECT(rep.cpu_frames == 1 && rep.gpu_frames == 0);
    hold(hold_seconds, "imagen demasiado ancha por la CPU", s, rounded.list, host);  // sin almacén: la CPU sin la imagen
    gpu_pages::Scene plain;
    gpu_pages::build(plain, host, gpu_pages::form_html, gpu_pages::form_css, 260, 140);
    rep = report_with(nullptr);
    EXPECT(aether_gpu_surface_render(s, plain.list, host, nullptr, 0, &rep) == AETHER_OK);
    EXPECT(rep.path == AETHER_GPU_SURFACE_PATH_GPU && rep.gpu_frames == 1 && rep.cpu_frames >= 1);
    // El mismo cuadro otra vez: la ventana ya lo muestra, no se repinta ni se
    // presenta, y cuenta como de GPU. Uno que pintó la CPU sí se repite.
    rep = report_with(nullptr);
    EXPECT(aether_gpu_surface_render(s, plain.list, host, nullptr, 0, &rep) == AETHER_OK);
    EXPECT(rep.path == AETHER_GPU_SURFACE_PATH_GPU && rep.gpu_frames == 2);
    // Argumentos del cuadro.
    EXPECT(aether_gpu_surface_render(s, plain.list, host, nullptr, 1, &rep) == AETHER_ERROR_INVALID_ARGUMENT);
    EXPECT(aether_gpu_surface_render(s, nullptr, host, nullptr, 0, &rep) == AETHER_ERROR_NULL_ARG);
    auto bad = report_with(nullptr);
    bad.size = 8;
    EXPECT(aether_gpu_surface_render(s, plain.list, host, nullptr, 0, &bad) == AETHER_ERROR_INVALID_ARGUMENT);
    // Sombra de 80 px de desenfoque (el tope es 64): en estricto el cuadro se
    // rechaza entero; con AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE se
    // aproxima, queda en el informe y la GPU pinta el resto.
    {
      gpu_pages::Scene blur;
      gpu_pages::build(blur, host, gpu_pages::wide_blur_html, gpu_pages::wide_blur_css, 260, 140);
      aether_surface_render_report_t render{};
      render.size = sizeof render;
      auto strict = report_with(&render);
      EXPECT(aether_gpu_surface_render(s, blur.list, host, nullptr, 0, &strict) != AETHER_OK);
      EXPECT(aether_gpu_surface_render(s, blur.list, host, nullptr, AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE, nullptr) ==
             AETHER_ERROR_INVALID_ARGUMENT);
      render = {};
      render.size = sizeof render;
      auto loose = report_with(&render);
      EXPECT(aether_gpu_surface_render(s, blur.list, host, nullptr, AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE, &loose) == AETHER_OK);
      std::printf("sombra de 80 px aproximada: camino %s, %u aproximados, %u omitidos, motivo %u\n", path_name(loose.path), render.degraded,
                  render.dropped, render.first_issue_reason);
      EXPECT(loose.path == AETHER_GPU_SURFACE_PATH_GPU && render.degraded + render.dropped >= 1 &&
             render.first_issue_reason == AETHER_RENDER_REASON_BOX_SHADOW_RANGE);
    }
    // 4. Cambio de tamaño, y tamaño cero (suspendida).
    set_client(hwnd, 400, 340);
    EXPECT(aether_gpu_surface_resize(s, 400, 340) == AETHER_OK);
    gpu_pages::Scene form;
    gpu_pages::build(form, host, gpu_pages::form_html, gpu_pages::form_css, 400, 340);
    rep = report_with(nullptr);
    EXPECT(aether_gpu_surface_render(s, form.list, host, nullptr, 0, &rep) == AETHER_OK && rep.path == AETHER_GPU_SURFACE_PATH_GPU);
    EXPECT(aether_gpu_surface_resize(s, 0, 0) == AETHER_OK);
    EXPECT(aether_gpu_surface_render(s, form.list, host, nullptr, 0, &rep) == AETHER_ERROR_SUSPENDED);
    EXPECT(aether_gpu_surface_resize(s, 400, 340) == AETHER_OK);
    EXPECT(aether_gpu_surface_destroy(s) == AETHER_OK);
    s = nullptr;
    aether_image_store_destroy(wide);
  }

  // 4 y 5. CPU_ONLY y tiempos: la página de tarjetas y una grande (1920x1080 px CSS, a escala 1 y 2, que es 4K).
  {
    const std::string big_html = gpu_pages::big_cards_html();
    // T6.8: el mismo panel con una miniatura (background-image) por tarjeta.
    const std::string thumb_html = gpu_pages::thumb_cards_html(), thumb_css = gpu_pages::thumb_cards_css();
    // T4.5 y T4.8: el mismo panel con texto en degradado y con sombra difusa.
    const std::string effects_css = gpu_pages::effects_cards_css();
    aether_image_store_t thumbs = nullptr;
    EXPECT(aether_image_store_create(&thumbs) == AETHER_OK);
    gpu_pages::add_thumb(thumbs);
    // T6.11: el panel con filtros de fondo encima.
    const std::string bar_html = gpu_pages::with_overlay(big_html, gpu_pages::glass_bar_html);
    const std::string dialog_html = gpu_pages::with_overlay(big_html, gpu_pages::glass_dialog_html), glass_css = gpu_pages::glass_big_css();
    // alt: CSS que se añade en los cuadros impares (nullptr: la barra de arriba cambia de color).
    struct Timed { const char* name; const char* html; const char* css; int w, h; uint32_t quarters; aether_image_store_t images;
                   const char* alt = nullptr; };
    const std::string rotated_html = gpu_pages::rotated_panel_html();
    const Timed timed[] = {
        {gpu_pages::pages[0].name, gpu_pages::pages[0].html, gpu_pages::pages[0].css, gpu_pages::pages[0].w, gpu_pages::pages[0].h, 4, nullptr},
        {"panel grande 1920x1080", big_html.c_str(), gpu_pages::big_cards_css, 1920, 1080, 4, nullptr},
        {"panel grande 4K (3840x2160)", big_html.c_str(), gpu_pages::big_cards_css, 1920, 1080, 8, nullptr},
        {"panel con miniaturas 1920x1080", thumb_html.c_str(), thumb_css.c_str(), 1920, 1080, 4, thumbs},
        {"panel con miniaturas 4K (3840x2160)", thumb_html.c_str(), thumb_css.c_str(), 1920, 1080, 8, thumbs},
        {"panel con barra de cristal 1920x1080", bar_html.c_str(), glass_css.c_str(), 1920, 1080, 4, nullptr},
        {"panel con barra de cristal 4K (3840x2160)", bar_html.c_str(), glass_css.c_str(), 1920, 1080, 8, nullptr},
        {"panel con velo y dialogo 1920x1080", dialog_html.c_str(), glass_css.c_str(), 1920, 1080, 4, nullptr},
        {"panel con velo y dialogo 4K (3840x2160)", dialog_html.c_str(), glass_css.c_str(), 1920, 1080, 8, nullptr},
        {"panel con efectos de texto 1920x1080", big_html.c_str(), effects_css.c_str(), 1920, 1080, 4, nullptr},
        {"panel con efectos de texto 4K (3840x2160)", big_html.c_str(), effects_css.c_str(), 1920, 1080, 8, nullptr},
        {"panel girado 1920x1080", rotated_html.c_str(), gpu_pages::rotated_panel_css, 1920, 1080, 4, nullptr, gpu_pages::rotated_panel_alt_css},
        {"panel girado 4K (3840x2160)", rotated_html.c_str(), gpu_pages::rotated_panel_css, 1920, 1080, 8, nullptr, gpu_pages::rotated_panel_alt_css},
    };
    for (const auto& page : timed) {
      const int pw = int((page.w * page.quarters + 2) / 4), ph = int((page.h * page.quarters + 2) / 4);
      // El tiempo solo vale si la ventana tiene el tamaño de la superficie.
      const bool sized = set_client(hwnd, pw, ph);
      EXPECT(sized);
      // Dos versiones de la página que se alternan cuadro a cuadro (la barra de
      // arriba cambia de color), para que ningún camino se ahorre el cuadro
      // por ser igual al anterior; con la misma lista siempre, el segundo
      // tiempo es el de un cuadro que no cambia.
      const std::string css_b = std::string(page.css) + (page.alt ? page.alt : ".bar{background-image:none;background-color:#7a2bd6}");
      gpu_pages::Scene scenes[2];
      gpu_pages::build(scenes[0], host, page.html, page.css, page.w, page.h, page.images);
      gpu_pages::build(scenes[1], host, page.html, css_b.c_str(), page.w, page.h, page.images);
      for (const bool changing : {true, false})
      for (const uint32_t mode : {0u, uint32_t(AETHER_GPU_SURFACE_CPU_ONLY)}) {
        aether_gpu_surface_t surface = nullptr;
        EXPECT(aether_gpu_surface_create(hwnd, page.w, page.h, page.quarters, extra | mode, &surface) == AETHER_OK);
        if (!surface) continue;
        std::vector<double> ms;
        uint32_t path = 0, refusal = 0;
        int32_t refused = -1;
        for (int f = 0; f < frames + 5; ++f) {
          auto rep = report_with(nullptr);
          const auto t0 = std::chrono::steady_clock::now();
          const auto st = aether_gpu_surface_render(surface, scenes[changing ? f % 2 : 0].list, host, page.images, 0, &rep);
          const auto t1 = std::chrono::steady_clock::now();
          if (st != AETHER_OK) {
            EXPECT(st == AETHER_OK);
            break;
          }
          path = rep.path;
          refusal = rep.gpu_refusal;
          refused = rep.gpu_refused_index;
          if (f >= 5) ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
          pump();
        }
        const bool cpu_only = mode != 0;
        EXPECT(path == (cpu_only ? AETHER_GPU_SURFACE_PATH_CPU : AETHER_GPU_SURFACE_PATH_GPU));
        if (!cpu_only && path != AETHER_GPU_SURFACE_PATH_GPU) std::printf("  (rechazo %u en el comando %d)\n", refusal, refused);
        std::sort(ms.begin(), ms.end());
        RECT client{};
        GetClientRect(hwnd, &client);
        std::printf("%s, %s, %s: pintar y presentar, mediana %.3f ms, p95 %.3f ms (%zu cuadros, superficie %dx%d, ventana %ldx%ld)\n", page.name,
                    changing ? "cambiando" : "sin cambios", cpu_only ? "por la CPU" : "por la GPU", median(ms), ms.empty() ? 0.0 : ms[std::min(ms.size() - 1, ms.size() * 95 / 100)],
                    ms.size(), pw, ph, client.right, client.bottom);
        EXPECT(aether_gpu_surface_destroy(surface) == AETHER_OK);
      }
    }
    aether_image_store_destroy(thumbs);
  }

  // 6. Repintado parcial.
  partial_repaint(hwnd, host, extra, frames);
  return finish();
}
