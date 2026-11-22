/* Ciclo 07 (§3.4, §4.2): coste y píxeles del kernel para opacity (K1–K8).
 * Modelo: native/tests/test_translate_cost.cpp (prepare/render), pero con el
 * ayudante nuevo require_prepare_error (K5: prepare debe FALLAR con código
 * 9, LIMIT_EXCEEDED; el prepare() heredado hace exit(1) si prepare falla).
 * Compila las fuentes internas en el binario (patrón test_gradient_angle_runtime):
 * el test + software_renderer.cpp + native_frame.cpp + las 3 fuentes de
 * preparación que usa prepare(Snapshot) (aether_command_source.cpp,
 * paint_snapshot.cpp, preparation_metrics.cpp; native_command_source.cpp
 * referencia símbolos ABI que solo existen en Core — desviación D1 del
 * ciclo 03). Sin enlazar AetherUI::Core. Sin assert() bajo NDEBUG: debe
 * pasar en Release (patrón require() + exit(1)).
 * Recuento: cada aserción suma 1 (prepare/get no cuentan, patrón del
 * ciclo 05); total 23 checks (§4.2).
 * Presupuesto por escena (§2.3): 120000 (viewport) + 120000 (Fill fondo) +
 * 240000 por grupo (surface_bytes/4 x 2) + píxeles del recto recortado; el
 * cargo de un grupo NO depende de su valor de opacidad (K3 == K1). BGRA en
 * las aserciones de píxel. */
#include "../src/rendering/software/software_renderer.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <utility>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace s = aether::rendering::software;

namespace {
size_t checks = 0;
void require(bool condition, const char* detail) {
  ++checks;
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s (check %zu)\n", detail, checks);
    std::exit(1);
  }
}

std::pair<std::optional<p::PreparedFrame>, int> prepare_result(std::vector<p::Command> commands) {
  auto r = p::prepare(p::Snapshot{std::move(commands)});
  if (!std::holds_alternative<p::PreparedFrame>(r))
    return {std::nullopt, int(std::get<p::Error>(r).code)};
  return {std::move(std::get<p::PreparedFrame>(r)), 0};
}

p::PreparedFrame prepare(std::vector<p::Command> commands) {
  auto r = prepare_result(std::move(commands));
  if (!r.first) {
    std::fprintf(stderr, "FAIL: prepare code=%d\n", r.second);
    std::exit(1);
  }
  return std::move(*r.first);
}

void require_prepare_error(std::vector<p::Command> commands, int want_code, const char* label) {
  ++checks;
  auto r = prepare_result(std::move(commands));
  if (r.first) {
    std::fprintf(stderr, "FAIL %s: prepare succeeded, want error %d\n", label, want_code);
    std::exit(1);
  }
  if (r.second != want_code) {
    std::fprintf(stderr, "FAIL %s: prepare code=%d want=%d\n", label, r.second, want_code);
    std::exit(1);
  }
}

Frame get(FrameStore& store) {
  std::optional<Frame> out;
  if (store.copy_confirmed(out) != FrameStatus::ok || !out) {
    std::fprintf(stderr, "FAIL: copy_confirmed\n");
    std::exit(1);
  }
  return *out;
}

std::array<int, 4> pixel(const Frame& f, int x, int y) {
  const auto n = std::size_t(y) * f.stride + std::size_t(x) * 4;
  return {f.pixels[n], f.pixels[n + 1], f.pixels[n + 2], f.pixels[n + 3]};
}

void require_pixel(FrameStore& store, int x, int y, std::array<int, 4> want, const char* label) {
  ++checks;
  const auto got = pixel(get(store), x, y);
  if (got != want) {
    std::fprintf(stderr, "FAIL %s: pixel (%d,%d) = (%d,%d,%d,%d), want (%d,%d,%d,%d)\n",
                 label, x, y, got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
    std::exit(1);
  }
}

void require_budget(const s::Result& r, std::uint64_t want, const char* label) {
  ++checks;
  if (r.status != s::Status::ok || r.pixel_budget != want) {
    std::fprintf(stderr, "FAIL %s: status=%d budget=%llu want=%llu\n", label, int(r.status),
                 (unsigned long long)r.pixel_budget, (unsigned long long)want);
    std::exit(1);
  }
}

p::Radii zero_radii() { return {0, 0, 0, 0, 0, 0, 0, 0}; }

p::Color white() { return {1, 1, 1, 1}; }
p::Color red() { return {1, 0, 0, 1}; }
p::Color green() { return {0, 1, 0, 1}; }

p::Fill fill(p::Rect rect, p::Color c) { return {rect, zero_radii(), c}; }

std::vector<p::GradientStop> two_stops() {
  return {p::GradientStop{0.0f, p::Color{1.0f, 0.0f, 0.0f, 1.0f}},
          p::GradientStop{1.0f, p::Color{0.0f, 0.0f, 1.0f, 1.0f}}};
}

p::LinearGradientFill gradient(double x, double y, double w, double h) {
  p::LinearGradientFill g{};
  g.rect = p::Rect{float(x), float(y), float(w), float(h)};
  g.gradient_rect = g.rect;
  g.radii = zero_radii();
  g.direction_x = 1;
  g.direction_y = 0;
  g.opacity = 1.0f;
  g.stops = two_stops();
  return g;
}

p::BoxShadow shadow4() {
  p::BoxShadow s{};
  s.rect = {24, 24, 100, 40};
  s.radii = zero_radii();
  s.shadow.offset_x = 4;
  s.shadow.offset_y = 4;
  s.shadow.blur_radius = 8;
  s.shadow.spread_radius = 0;
  s.shadow.color = {0, 0, 0, 1};
  s.shadow.inset = AETHER_FALSE;
  return s;
}
}  // namespace

int main() {
  FrameStore store;
  require(store.resize({400, 300, 1}) == FrameStatus::ok, "resize 400x300");
  /* K1: .5 simple. 490000 = 120000 viewport + 120000 fondo + 240000 grupo + 10000 fill. */
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, white()), p::BeginOpacity{1, 0, .5f},
                                       fill({0, 0, 100, 100}, red()), p::EndOpacity{1}}));
    require_budget(r, 490000, "K1 budget");
    require_pixel(store, 60, 40, {127, 127, 255, 255}, "K1 (60,40)");
    require_pixel(store, 200, 200, {255, 255, 255, 255}, "K1 fondo");
  }
  /* K2: anidados .5/.5. 731000 = 120000+120000+240000+10000+240000+1000. */
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, white()), p::BeginOpacity{1, 0, .5f},
                                       fill({0, 0, 100, 100}, red()), p::BeginOpacity{2, 1, .5f},
                                       fill({10, 10, 50, 20}, green()), p::EndOpacity{2}, p::EndOpacity{1}}));
    require_budget(r, 731000, "K2 budget");
    require_pixel(store, 35, 20, {127, 191, 191, 255}, "K2 interior");
    require_pixel(store, 90, 90, {127, 127, 255, 255}, "K2 exterior solo");
  }
  /* K3: opacity 0: mismo coste que K1 (el cargo no depende del valor). */
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, white()), p::BeginOpacity{1, 0, 0.f},
                                       fill({0, 0, 100, 100}, red()), p::EndOpacity{1}}));
    require_budget(r, 490000, "K3 budget");
    require_pixel(store, 60, 40, {255, 255, 255, 255}, "K3 invisible");
  }
  /* K4: 8 niveles. 2170000 = 120000+120000+8*240000+10000. */
  {
    std::vector<p::Command> cmds{fill({0, 0, 400, 300}, white())};
    for (uint64_t i = 1; i <= 8; ++i) cmds.push_back(p::BeginOpacity{i, i - 1, .5f});
    cmds.push_back(fill({0, 0, 100, 100}, red()));
    for (uint64_t i = 8; i >= 1; --i) cmds.push_back(p::EndOpacity{i});
    auto r = s::render(store, prepare(std::move(cmds)));
    require_budget(r, 2170000, "K4 budget");
    require_pixel(store, 50, 50, {254, 254, 255, 255}, "K4 8 niveles");
  }
  /* K5: 9 niveles -> prepare rechaza con LIMIT_EXCEEDED (codigo 9); el
     render nunca se alcanza. El limite del kernel (depth>8,
     render_kernel.h:260) queda tapado por prepare en toda ruta publica. */
  {
    std::vector<p::Command> cmds{fill({0, 0, 400, 300}, white())};
    for (uint64_t i = 1; i <= 9; ++i) cmds.push_back(p::BeginOpacity{i, i - 1, .5f});
    cmds.push_back(fill({0, 0, 100, 100}, red()));
    for (uint64_t i = 9; i >= 1; --i) cmds.push_back(p::EndOpacity{i});
    require_prepare_error(std::move(cmds), 9, "K5 prepare==LIMIT_EXCEEDED");
  }
  /* K6: dos grupos hermanos. 740000 = 120000 viewport + 120000 fondo +
     240000 grupo1 + 10000 fill1 + 240000 grupo2 + 10000 fill2 (medido;
     la suma a mano del plan inicial, 730000, no cuadraba con sus propios
     sumandos: manda lo medido, §0.4). */
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, white()), p::BeginOpacity{1, 0, .5f},
                                       fill({0, 0, 100, 100}, red()), p::EndOpacity{1},
                                       p::BeginOpacity{2, 0, .5f}, fill({200, 0, 100, 100}, green()), p::EndOpacity{2}}));
    require_budget(r, 740000, "K6 budget");
    require_pixel(store, 50, 50, {127, 127, 255, 255}, "K6 rojo");
    require_pixel(store, 250, 50, {127, 255, 127, 255}, "K6 verde");
  }
  /* K7: grupo con opacity 1.0 (el kernel cobra igual; la ruta de superficie
     no emite el grupo: el builder solo agrupa si opacity != 1). */
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, white()), p::BeginOpacity{1, 0, 1.0f},
                                       fill({0, 0, 100, 100}, red()), p::EndOpacity{1}}));
    require_budget(r, 490000, "K7 budget");
    require_pixel(store, 50, 50, {0, 0, 255, 255}, "K7 opaco identidad");
  }
  /* K8: secuencia exacta de la pagina O7 (gradiente + sombra en un grupo),
     viewport 200x100. Presupuesto y pixeles medidos, no calculados (§0.5:
     el centro del gradiente es t=0,505, no t=0,5). */
  {
    FrameStore s200;
    require(s200.resize({200, 100, 1}) == FrameStatus::ok, "resize 200x100");
    auto r = s::render(s200, prepare({fill({0, 0, 200, 100}, white()), p::BeginOpacity{1, 0, .5f},
                                      shadow4(), gradient(24, 24, 100, 40), p::EndOpacity{1}}));
    require_budget(r, 155232, "K8 budget");
    require_pixel(s200, 74, 44, {192, 127, 190, 255}, "K8 gradiente centro");
    require_pixel(s200, 130, 50, {221, 221, 221, 255}, "K8 sombra (130,50)");
    require_pixel(s200, 128, 64, {208, 208, 208, 255}, "K8 sombra (128,64)");
    require_pixel(s200, 126, 30, {194, 194, 194, 255}, "K8 sombra (126,30)");
  }
  std::printf("OPACITY COST PASS (%zu checks)\n", checks);
  return 0;
}
