// Render propio, T4.2 decimoquinto paso: bordes rectos (sin radios) con lados
// punteados, dobles, groove, ridge, inset u outset fuera del interior de banda
// (straight_styled_sums). El bucle de muestras de esos pixeles calcula el tono
// de los estilos por capas una vez por lado y fila (o columna) de muestras, y
// los dos terminos de la prueba del punteado una vez por lado y columna o fila.
// Esta prueba fija:
//  1. que pintar con el atajo y sin el (straight_styled_off), por tramos y por
//     el oraculo, da los mismos bytes, con grupos al azar en posiciones y
//     grosores fraccionarios, lados ausentes o de grosor 0, estilos mezclados
//     (tambien solido y discontinuo; uno de cada cuatro grupos con todos los
//     lados punteados, para las esquinas de dos punteados), alfa parcial, desplazamientos
//     fraccionarios del pintado y recortes redondeados que cortan el borde;
//  2. que border_math::dot da lo mismo que e2 + v2 <= t*t/4 con dot_terms en
//     muestras densas de cada lado, tambien en los empates exactos del disco;
//  3. que el atajo se usa de verdad: pixeles y muestras punteadas resueltas
//     por las tablas, grupos con recorte y grupos trasladados;
//  4. lo mismo que en 1 en esquinas de dos lados punteados que corta el arco
//     de un recorte redondeado (cada lado recuerda sus propias filas y
//     columnas: la primera fila de un lado en el pixel no siempre es la mas
//     ancha);
//  5. que con radios el atajo no se usa: los mismos bytes con el interruptor
//     encendido o apagado, tambien bajo un recorte redondeado.
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include "../src/rendering/software/border_math.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace s = aether::rendering::software;
namespace k = aether::rendering::software::render_kernel;
namespace bm = aether::rendering::software::border_math;

namespace {
int failures = 0;
void require(bool ok, const char* what, int t = -1) {
  if (!ok) { if (failures < 20) std::fprintf(stderr, "FAIL caso %d: %s\n", t, what); ++failures; }
}
constexpr int W = 320, H = 260;
const std::uint32_t styles[] = {AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_RIDGE,
                                AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET, AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DASHED};

p::BorderGroup random_group(std::mt19937& rng, int t) {
  std::uniform_real_distribution<double> U(0, 1);
  // Medio pixel, octavos o al azar: empates exactos con las filas de muestras.
  const auto coord = [&](double v) { return t % 3 == 0 ? v : t % 3 == 1 ? std::floor(v * 8) / 8 : std::floor(v * 2) / 2; };
  const double l = coord(2 + U(rng) * 30), top = coord(2 + U(rng) * 30);
  const double w = coord(30 + U(rng) * (W - 40 - l)), h = coord(30 + U(rng) * (H - 40 - top));
  double th[4];
  for (double& v : th) {
    const double r = U(rng);
    v = r < .08 ? 0 : r < .3 ? coord(.3 + U(rng) * 2.9) : r < .9 ? coord(3 + U(rng) * 10) : coord(13 + U(rng) * 20);
  }
  if (th[1] + th[3] >= w - 1) th[1] = th[3] = 2;
  if (th[0] + th[2] >= h - 1) th[0] = th[2] = 2;
  p::BorderGroup g{};
  g.outer = {float(l), float(top), float(w), float(h)};
  g.inner = {float(l + th[3]), float(top + th[0]), float(w - th[1] - th[3]), float(h - th[0] - th[2])};
  for (int s = 0; s < 4; ++s) {
    const std::uint32_t style = U(rng) < .85 ? styles[std::size_t(U(rng) * 6) % 6] : styles[6 + std::size_t(U(rng) * 2) % 2];
    const float a = U(rng) < .5 ? 1.f : float(.2 + U(rng) * .8);
    g.sides[std::size_t(s)] = {th[s] > 0 && U(rng) < .95, int(style), {float(U(rng)), float(U(rng)), float(U(rng)), a}};
  }
  // Uno de cada cuatro, todos los lados punteados: esquinas donde dos lados
  // punteados se reparten las muestras de un pixel (cada lado con sus tablas).
  if (t % 4 == 3) for (auto& side : g.sides) side.style = AETHER_BORDER_STYLE_DOTTED;
  // Un grupo sin ningun lado presente no es valido (prepare lo rechaza).
  if (!g.sides[0].present && !g.sides[1].present && !g.sides[2].present && !g.sides[3].present)
    g.sides[std::size_t(std::max_element(th, th + 4) - th)].present = true;
  return g;
}

struct Case { p::BorderGroup g; float dx{}, dy{}; bool clip{}; p::Rect clip_rect{}; float clip_r{}; };

std::vector<std::uint8_t> paint(const Case& c, bool reference, bool fast) {
  k::straight_styled_off = !fast;
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  std::vector<p::Command> commands;
  if (c.clip) commands.push_back(p::PushClip{c.clip_rect, {c.clip_r, c.clip_r, c.clip_r, c.clip_r, c.clip_r, c.clip_r, c.clip_r, c.clip_r}});
  if (c.dx != 0 || c.dy != 0) commands.push_back(p::PushTransform{{1, 0, 0, 1, c.dx, c.dy}});
  commands.push_back(c.g);
  if (c.dx != 0 || c.dy != 0) commands.push_back(p::PopTransform{});
  if (c.clip) commands.push_back(p::PopClip{});
  auto prepared = p::prepare(p::Snapshot{commands});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { const auto& e = std::get<p::Error>(prepared); std::fprintf(stderr, "FAIL prepare codigo %d orden %zu\n", int(e.code), e.index.value_or(99)); std::exit(1); }
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  k::straight_styled_off = false;
  if (r.status != s::Status::ok) return {};
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
  return {view.begin(), view.end()};
}
}  // namespace

int main() {
  std::mt19937 rng(20261217u);
  std::uniform_real_distribution<double> U(0, 1);
  // 2. dot() y dot_terms.
  std::uint64_t dot_samples = 0, dot_inside = 0, dot_ties = 0;
  for (int t = 0; t < 200; ++t) {
    const auto g = random_group(rng, t);
    for (int side = 0; side < 4; ++side) {
      const double th = bm::thickness(g, side);
      if (!(th > 0)) continue;
      for (int i = 0; i < 400; ++i) {
        double x = g.outer.x + U(rng) * g.outer.width, y = g.outer.y + U(rng) * g.outer.height;
        if (i % 4 == 0) {
          // Sobre el borde del disco: la muestra con e2 + v2 justo en t*t/4
          // cuando el redondeo lo permite.
          double e2, v2; bm::dot_terms(g, side, x, y, e2, v2);
          const double want = std::sqrt(std::max(0.0, th * th / 4 - e2));
          const double d = side == 0 ? g.outer.y + th / 2 + want : side == 2 ? double(g.outer.y) + g.outer.height - th / 2 - want
                         : side == 1 ? double(g.outer.x) + g.outer.width - th / 2 - want : g.outer.x + th / 2 + want;
          (side % 2 == 0 ? y : x) = d;
        }
        double e2, v2; bm::dot_terms(g, side, x, y, e2, v2);
        const bool want = e2 + v2 <= th * th / 4;
        require(bm::dot(g, side, x, y) == want, "dot = dot_terms", t);
        ++dot_samples; dot_inside += want;
        dot_ties += e2 + v2 == th * th / 4;
      }
    }
  }
  require(dot_samples > 100000 && dot_inside > 10000 && dot_inside < dot_samples && dot_ties > 100, "muestras de dot dentro, fuera y en el borde exacto");
  std::printf("dot: %llu muestras, %llu dentro, %llu en el borde exacto\n", (unsigned long long)dot_samples, (unsigned long long)dot_inside,
              (unsigned long long)dot_ties);

  // 1 y 3. Bytes con y sin el atajo.
  int groups = 0, clipped = 0, translated = 0, refused = 0, compared = 0;
  for (int t = 0; t < 420; ++t) {
    Case c;
    c.g = random_group(rng, t);
    if (t % 4 == 1) { c.dx = float(std::floor((U(rng) * 6 - 3) * 64) / 64); c.dy = float(std::floor((U(rng) * 6 - 3) * 64) / 64); }
    if (t % 3 == 2) {
      // Un recorte redondeado que corta el borde por alguna esquina o lado.
      const double cx = c.g.outer.x + U(rng) * c.g.outer.width * .5, cy = c.g.outer.y + U(rng) * c.g.outer.height * .5;
      c.clip = true; c.clip_rect = {float(cx), float(cy), float(10 + U(rng) * (W - cx)), float(10 + U(rng) * (H - cy))};
      c.clip_r = float(1 + U(rng) * 20);
    }
    ++groups; translated += c.dx != 0 || c.dy != 0; clipped += c.clip;
    for (const bool reference : {true, false}) {
      const auto fast = paint(c, reference, true), slow = paint(c, reference, false);
      if (fast.empty() || slow.empty()) { require(fast.empty() == slow.empty(), "mismo estado", t); ++refused; continue; }
      ++compared;
      if (fast != slow) {
        std::size_t first = 0; while (first < fast.size() && fast[first] == slow[first]) ++first;
        std::fprintf(stderr, "  caso %d %s: pixel %zu %zu atajo %d sin atajo %d\n", t, reference ? "oraculo" : "tramos", (first / 4) % W, (first / 4) / W,
                     fast[first], slow[first]);
      }
      require(fast == slow, reference ? "oraculo: atajo = bucle de muestras" : "tramos: atajo = bucle de muestras", t);
    }
  }
  // Algunos grupos se rechazan (p. ej. discontinuos demasiado finos); con el
  // atajo y sin el por igual.
  require(compared > 10 * refused, "casi todos los grupos se pintan");
  require(translated > 50 && clipped > 50, "grupos trasladados y con recorte");
  // 4. Esquinas de dos lados punteados cortadas por el arco de un recorte
  // redondeado: la primera fila de muestras de un lado en el pixel puede no
  // ser la mas ancha, y cada lado tiene que recordar sus propias columnas y
  // filas de la prueba del disco.
  int corner_cases = 0;
  for (int t = 0; t < 600; ++t) {
    Case c;
    const double l = 20 + std::floor(U(rng) * 64) / 64, top = 20 + std::floor(U(rng) * 64) / 64;
    const double th[4] = {1 + U(rng) * 7, 1 + U(rng) * 7, 1 + U(rng) * 7, 1 + U(rng) * 7};
    c.g.outer = {float(l), float(top), 120.f, 90.f};
    c.g.inner = {float(l + th[3]), float(top + th[0]), float(120 - th[1] - th[3]), float(90 - th[0] - th[2])};
    for (int s = 0; s < 4; ++s) c.g.sides[std::size_t(s)] = {true, AETHER_BORDER_STYLE_DOTTED, {float(U(rng)), float(U(rng)), float(U(rng)), 1.f}};
    // El arco del recorte pasa cerca de la esquina exterior de arriba a la
    // izquierda o de arriba a la derecha.
    const float r = float(3 + U(rng) * 12), back = float(r * (.15 + U(rng) * .3));
    c.clip = true; c.clip_r = r;
    if (t % 2 == 0) c.clip_rect = {float(l) - back, float(top) - back, 200.f, 150.f};
    else c.clip_rect = {float(l + 120) + back - 200.f, float(top) - back, 200.f, 150.f};
    const auto fast = paint(c, true, true), slow = paint(c, true, false);
    if (fast.empty() || slow.empty()) { require(fast.empty() == slow.empty(), "esquina recortada: mismo estado", t); continue; }
    ++corner_cases;
    require(fast == slow, "esquina punteada recortada: atajo = bucle de muestras", t);
  }
  require(corner_cases > 500, "esquinas punteadas recortadas pintadas");
  // 5. Con radios el atajo no se usa (el tono y el lado de cada muestra son
  // los de las curvas): los mismos bytes con el interruptor encendido o
  // apagado, tambien en los pixeles de banda y bajo un recorte redondeado.
  int rounded_cases = 0;
  for (int t = 0; t < 160; ++t) {
    Case c;
    c.g = random_group(rng, t);
    const double rmax = std::min(c.g.outer.width, c.g.outer.height) / 2;
    const float rx = float(2 + U(rng) * (rmax - 2)), ry = float(2 + U(rng) * (rmax - 2));
    c.g.outer_radii = {rx, ry, rx, ry, rx, ry, rx, ry};
    const float l = c.g.inner.x - c.g.outer.x, top = c.g.inner.y - c.g.outer.y;
    const float r = c.g.outer.x + c.g.outer.width - c.g.inner.x - c.g.inner.width, b = c.g.outer.y + c.g.outer.height - c.g.inner.y - c.g.inner.height;
    c.g.inner_radii = {std::max(0.f, rx - l), std::max(0.f, ry - top), std::max(0.f, rx - r), std::max(0.f, ry - top),
                       std::max(0.f, rx - r), std::max(0.f, ry - b), std::max(0.f, rx - l), std::max(0.f, ry - b)};
    if (t % 2 == 0) {
      const double cx = c.g.outer.x + U(rng) * c.g.outer.width * .5, cy = c.g.outer.y + U(rng) * c.g.outer.height * .5;
      c.clip = true; c.clip_rect = {float(cx), float(cy), float(10 + U(rng) * (W - cx)), float(10 + U(rng) * (H - cy))};
      c.clip_r = float(1 + U(rng) * 20);
    }
    const auto fast = paint(c, true, true), slow = paint(c, true, false);
    if (fast.empty() || slow.empty()) { require(fast.empty() == slow.empty(), "con radios: mismo estado", t); continue; }
    ++rounded_cases;
    require(fast == slow, "con radios: el interruptor no cambia nada", t);
  }
  require(rounded_cases > 100, "bordes con radios pintados");
#ifdef AETHER_STRAIGHT_STYLE_COUNT
  require(k::straight_styled_pixels > 20000 && k::straight_dotted_samples > 500000, "el atajo resuelve pixeles y muestras punteadas");
  std::printf("atajo: %llu pixeles, %llu muestras punteadas\n", k::straight_styled_pixels, k::straight_dotted_samples);
#endif
  std::printf("%d grupos (%d trasladados, %d con recorte), %d pinturas comparadas, %d rechazadas\n", groups, translated, clipped, compared, refused);
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::printf("ok\n");
  return 0;
}
