// Render propio, T1.3: el nucleo cuenta un coste neutral por tipo de operacion
// (Result::cost) y la CPU lo convierte a su presupuesto con una tabla de
// factores. Esta prueba fija esa tabla: la suma de cuentas por factor tiene que
// ser exactamente el trabajo cobrado (pixel_budget) en escenas que usan todos
// los tipos, y un rechazo por limite tiene que nombrar el tipo que lo agoto.
// Si alguien cambia un factor, cambian los rechazos de la CPU y esta prueba
// falla: subir o bajar un limite es una decision aparte (T4.13).
// Mutaciones comprobadas a mano: cambiar un factor de la tabla del nucleo, o no
// anotar las cuentas de un tipo, hace fallar esta prueba.
#include "../src/rendering/software/software_renderer.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace s = aether::rendering::software;
using K = s::CostKind;

namespace {
void require(bool ok, const char* what) {
  if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); std::exit(1); }
}
// Copia de la tabla de la CPU: es la que decide que se rechaza.
std::uint64_t factor(K k) {
  switch (k) {
    case K::target_pixels: return 1;        case K::layer_pixels: return 2;
    case K::fill_pixels: return 1;          case K::rounded_fill_pixels: return 2;
    case K::stroke_pixels: return 2;        case K::rounded_stroke_pixels: return 4;
    case K::corner_samples: return 256;     case K::gradient_pixels: return 1;
    case K::gradient_edge_pixels: return 2048; case K::border_pixels: return 1;
    case K::border_edge_pixels: return 1024; case K::shadow_lines: return 256;
    case K::shadow_pixels: return 2;        case K::glyph_pixels: return 1;
    case K::filtered_glyph_pixels: return 9; case K::image_pixels: return 4;
    case K::clip_pixels: return 2;          case K::clip_corner_samples: return 768;
    case K::shadow_corner_evaluations: return 32; case K::shadow_corner_terms: return 1;
    case K::dash_arc_pixels: return 256 * 32;
    case K::dash_band_pixels: return 16 * 4;
    case K::shadow_clip_lines: return 16 * 256;
    case K::shadow_clip_pixels: return 64;
    case K::shadow_clip_tests: return 36;
    case K::dot_centers: return 64 * 32;
    case K::dash_cut_evaluations: return 32;
    case K::dash_cut_pixels: return 256 * 4;
    case K::count: break;
  }
  return 0;
}
std::uint64_t converted(const s::FrameCost& c) {
  std::uint64_t sum = 0;
  for (unsigned k = 0; k < unsigned(K::count); ++k) sum += c.counts[k] * factor(K(k));
  return sum;
}
p::Radii radii(float r) { return {r, r, r, r, r, r, r, r}; }
p::PreparedFrame prepare(std::vector<p::Command> commands) {
  auto r = p::prepare(p::Snapshot{std::move(commands)});
  require(std::holds_alternative<p::PreparedFrame>(r), "prepare");
  return std::move(std::get<p::PreparedFrame>(r));
}
p::LinearGradientFill gradient(float x, float y, float w, float h, float radius) {
  p::LinearGradientFill g{};
  g.rect = {x, y, w, h}; g.gradient_rect = g.rect; g.radii = radii(radius);
  g.direction_x = 1; g.direction_y = 0; g.opacity = 1;
  g.stops = {{0, {1, 0, 0, 1}}, {1, {0, 0, 1, 1}}};
  return g;
}
p::BorderGroup border(float x, float y, float w, float h, float width) {
  p::BorderGroup b{};
  b.outer = {x, y, w, h}; b.inner = {x + width, y + width, w - 2 * width, h - 2 * width};
  for (auto& side : b.sides) side = {true, AETHER_BORDER_STYLE_SOLID, {.2f, .3f, .4f, 1}};
  return b;
}
p::BorderGroup rounded_dashed(float x, float y, float w, float h, float width, float r) {
  auto b = border(x, y, w, h, width);
  b.outer_radii = radii(r); b.inner_radii = radii(r - width);
  b.sides[0].style = AETHER_BORDER_STYLE_DASHED;
  return b;
}
p::BorderGroup rounded_dotted(float x, float y, float w, float h, float width, float r) {
  auto b = border(x, y, w, h, width);
  b.outer_radii = radii(r); b.inner_radii = radii(r - width);
  b.sides[2].style = AETHER_BORDER_STYLE_DOTTED;
  return b;
}
p::BoxShadow shadow(float x, float y, float w, float h, p::Radii r = {}) {
  return {{x, y, w, h}, r, aether_shadow{3, 4, 6, 1, {.1f, .2f, .6f, .8f}, 0}};
}
s::Result render(std::vector<p::Command> commands, int w = 200, int h = 200) {
  FrameStore store;
  require(store.resize({w, h, 1}) == FrameStatus::ok, "resize");
  return s::render(store, prepare(std::move(commands)));
}
}  // namespace

int main() {
  // Todos los tipos menos texto e imagen, que no pasan por esta entrada.
  const auto all = render({
      p::Fill{{0, 0, 200, 200}, {}, {1, 1, 1, 1}},
      p::Fill{{10, 10, 50, 40}, radii(8), {.5f, .2f, .1f, 1}},
      p::Stroke{{70, 10, 50, 40}, {}, 3, {0, 0, 0, 1}},
      p::Stroke{{130, 10, 50, 40}, radii(6), 2, {0, .4f, 0, 1}},
      gradient(10, 60, 80, 30, 6),
      border(100, 60, 80, 40, 4),
      rounded_dashed(125, 105, 70, 40, 3, 10),
      rounded_dotted(60, 150, 50, 40, 3, 9),
      shadow(20, 110, 60, 40),
      shadow(20, 160, 60, 30, radii(8)),
      p::BeginOpacity{1, 0, .5f},
      p::Fill{{100, 110, 60, 40}, {}, {.3f, .3f, .9f, 1}},
      p::EndOpacity{1},
      p::PushClip{{120, 150, 60, 40}, radii(10)},
      p::Fill{{110, 140, 80, 60}, {}, {.9f, .6f, .1f, 1}},
      shadow(130, 160, 30, 20),
      p::PopClip{},
  });
  require(all.status == s::Status::ok, "escena con todos los tipos se pinta");
  require(all.cost.exceeded == K::count, "sin rechazo no hay tipo agotado");
  require(converted(all.cost) == all.pixel_budget, "cuentas por factor = trabajo cobrado");
  const K used[] = {K::target_pixels, K::layer_pixels, K::fill_pixels, K::rounded_fill_pixels,
                    K::stroke_pixels, K::rounded_stroke_pixels, K::corner_samples,
                    K::gradient_pixels, K::gradient_edge_pixels, K::border_pixels,
                    K::border_edge_pixels, K::shadow_lines, K::shadow_pixels, K::clip_pixels,
                    K::clip_corner_samples, K::shadow_corner_evaluations, K::shadow_corner_terms,
                    K::dash_arc_pixels, K::dash_band_pixels, K::shadow_clip_lines, K::shadow_clip_pixels,
                    K::shadow_clip_tests, K::dot_centers, K::dash_cut_evaluations, K::dash_cut_pixels};
  for (auto k : used) if (all.cost[k] == 0) { std::fprintf(stderr, "FAIL: tipo %u sin cuentas\n", unsigned(k)); return 1; }
  require(all.cost[K::target_pixels] == 200u * 200u, "el objetivo cuenta un pixel por pixel");

  // Rechazos: el tipo que agota el presupuesto y la parte cobrada antes.
  struct Case { const char* what; std::vector<p::Command> commands; K kind; };
  std::vector<Case> cases;
  cases.push_back({"rellenos", std::vector<p::Command>(1300, p::Fill{{0, 0, 200, 200}, {}, {1, 0, 0, 1}}), K::fill_pixels});
  cases.push_back({"sombras", std::vector<p::Command>(20000, shadow(10, 10, 150, 150)), K::shadow_lines});
  cases.push_back({"bordes", std::vector<p::Command>(2000, border(0, 0, 200, 200, 10)), K::border_edge_pixels});
  cases.push_back({"esquinas", std::vector<p::Command>(4000, p::Fill{{0, 0, 200, 200}, radii(60), {1, 0, 0, 1}}), K::corner_samples});
  for (auto& c : cases) {
    const auto r = render(std::move(c.commands));
    if (r.status != s::Status::limit_exceeded || r.cost.exceeded != c.kind) {
      std::fprintf(stderr, "FAIL %s: estado %d, tipo %u\n", c.what, int(r.status), unsigned(r.cost.exceeded));
      return 1;
    }
    require(converted(r.cost) <= 50000000u, "lo cobrado antes del rechazo cabe en el tope");
  }
  // El tope crece con el objetivo (T1.3): nunca baja de 50 millones, y por
  // encima de unos 2,08 millones de pixeles permite 24 unidades por pixel.
  require(render({p::Fill{{0, 0, 200, 200}, {}, {1, 1, 1, 1}}}).cost.limit == 50000000u, "200x200: tope de 50 millones");
  require(render({p::Fill{{0, 0, 1920, 1080}, {}, {1, 1, 1, 1}}}, 1920, 1080).cost.limit == 50000000u, "1080p: tope de 50 millones");
  {
    // 3000x3000: 9 millones de pixeles, tope 216 millones.
    const std::uint64_t px = 3000u * 3000u;
    std::vector<p::Command> ten(10, p::Fill{{0, 0, 3000, 3000}, {}, {0, 0, 1, 1}});
    const auto big = render(std::move(ten), 3000, 3000);
    require(big.cost.limit == px * 24, "3000x3000: tope de 24 unidades por pixel");
    require(big.status == s::Status::ok && big.pixel_budget == 11 * px, "99 millones caben en un objetivo grande");
    std::vector<p::Command> many(30, p::Fill{{0, 0, 3000, 3000}, {}, {0, 0, 1, 1}});
    const auto over = render(std::move(many), 3000, 3000);
    require(over.status == s::Status::limit_exceeded && over.cost.exceeded == K::fill_pixels, "279 millones no caben");
    require(converted(over.cost) <= px * 24, "lo cobrado antes del rechazo cabe en el tope grande");
    // El mismo trabajo en un objetivo de 1080p se rechaza, como antes.
    std::vector<p::Command> small(30, p::Fill{{0, 0, 1920, 1080}, {}, {0, 0, 1, 1}});
    const auto r = render(std::move(small), 1920, 1080);
    require(r.status == s::Status::limit_exceeded && r.cost.limit == 50000000u, "1080p sigue con el tope fijo");
  }
  std::puts("coste neutral: tabla de la CPU fijada, 1 escena, 4 rechazos y tope que crece con el objetivo");
  return 0;
}
