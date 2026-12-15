// Render propio, T4.2 primer paso: relleno de color con radios por esquina y
// elipticos. Esta prueba fija:
//  1. que el rasterizado rapido (tramos) y el oraculo pixel a pixel dan los
//     mismos bytes en 400 figuras al azar, con coordenadas fraccionarias, radios
//     reducidos por la regla de CSS y colores translucidos;
//  2. que la cobertura de cada pixel esta a menos de 1/10 de la verdadera
//     (calculada aparte con 256 x 256 muestras por pixel);
//  3. que reflejar la figura en horizontal o en vertical refleja el cuadro byte
//     a byte;
//  4. que una esquina circular sola pinta lo mismo que un radio uniforme en esa
//     esquina.
// Mutaciones comprobadas a mano: cambiar el orden de las esquinas, usar el radio
// horizontal en el eje vertical, o recortar mal el tramo central hacen fallar
// esta prueba.
#include "../src/rendering/software/software_renderer.h"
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

namespace {
int failures = 0;
void require(bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; } }
constexpr int W = 160, H = 120;
std::vector<std::uint8_t> paint(std::vector<p::Command> commands, bool reference) {
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  auto prepared = p::prepare(p::Snapshot{std::move(commands)});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { std::fprintf(stderr, "FAIL prepare\n"); std::exit(1); }
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  if (r.status != s::Status::ok) { std::fprintf(stderr, "FAIL render estado %d motivo %s\n", int(r.status), resolved::refusal_name(r.refused)); std::exit(1); }
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
  return {view.begin(), view.end()};
}
// Verdad independiente: el mismo predicado escrito de otra forma (distancia
// normalizada al centro de la esquina), con 256 x 256 muestras por pixel.
double truth(const p::Rect& rect, const p::Radii& q, int x, int y) {
  const double l = rect.x, t = rect.y, r = l + rect.width, b = t + rect.height;
  const double cx[4] = {l + q.top_left_x, r - q.top_right_x, r - q.bottom_right_x, l + q.bottom_left_x};
  const double cy[4] = {t + q.top_left_y, t + q.top_right_y, b - q.bottom_right_y, b - q.bottom_left_y};
  const double rx[4] = {q.top_left_x, q.top_right_x, q.bottom_right_x, q.bottom_left_x};
  const double ry[4] = {q.top_left_y, q.top_right_y, q.bottom_right_y, q.bottom_left_y};
  const int sx[4] = {-1, 1, 1, -1}, sy[4] = {-1, -1, 1, 1};
  long inside = 0;
  for (int j = 0; j < 256; ++j) for (int i = 0; i < 256; ++i) {
    const double px = x + (i + .5) / 256, py = y + (j + .5) / 256;
    if (px < l || px > r || py < t || py > b) continue;
    bool in = true;
    for (int k = 0; k < 4 && in; ++k) {
      const double dx = (px - cx[k]) * sx[k], dy = (py - cy[k]) * sy[k];
      if (dx > 0 && dy > 0) in = (dx / rx[k]) * (dx / rx[k]) + (dy / ry[k]) * (dy / ry[k]) <= 1;
    }
    inside += in;
  }
  return inside / 65536.0;
}
// Regla de CSS (Backgrounds 3, 5.5): si dos radios vecinos no caben en su lado,
// todos se reducen por el mismo factor.
void fit(p::Radii& q, float w, float h) {
  double f = 1;
  const auto limit = [&](double sum, double side) { if (sum > side) f = std::min(f, side / sum); };
  limit(q.top_left_x + q.top_right_x, w); limit(q.bottom_left_x + q.bottom_right_x, w);
  limit(q.top_left_y + q.bottom_left_y, h); limit(q.top_right_y + q.bottom_right_y, h);
  if (f < 1) for (float* v : {&q.top_left_x, &q.top_left_y, &q.top_right_x, &q.top_right_y, &q.bottom_right_x, &q.bottom_right_y, &q.bottom_left_x, &q.bottom_left_y}) *v = float(*v * f);
}
const p::Fill white{{0, 0, W, H}, {}, {1, 1, 1, 1}};
}  // namespace

int main() {
  // 1 y 2. Figuras al azar.
  std::mt19937 rng(20261215);
  std::uniform_real_distribution<float> u(0, 1);
  int checked = 0, worst = 0;
  for (int n = 0; n < 400; ++n) {
    p::Rect rect{float(std::floor(u(rng) * 400) / 8 - 10), float(std::floor(u(rng) * 300) / 8 - 8), 20 + u(rng) * 110, 16 + u(rng) * 90};
    p::Radii q{};
    for (float* v : {&q.top_left_x, &q.top_left_y, &q.top_right_x, &q.top_right_y, &q.bottom_right_x, &q.bottom_right_y, &q.bottom_left_x, &q.bottom_left_y})
      *v = u(rng) < .2f ? 0.f : u(rng) * 60;
    fit(q, rect.width, rect.height);
    const bool opaque = n % 2 == 0;
    const p::Color color{u(rng), u(rng), u(rng), opaque ? 1.f : .3f + .6f * u(rng)};
    const p::Fill shape{rect, q, color};
    const auto fast = paint({white, shape}, false);
    const auto ref = paint({white, shape}, true);
    if (fast != ref) { std::fprintf(stderr, "FAIL figura %d: tramos y oraculo difieren\n", n); ++failures; }
    if (n % 8 == 0) {
      // Negro opaco sobre blanco: el canal es 255 * (1 - cobertura).
      const auto black = paint({white, p::Fill{rect, q, {0, 0, 0, 1}}}, false);
      const int x0 = std::max(0, int(std::floor(rect.x))), x1 = std::min(W, int(std::ceil(rect.x + rect.width)));
      const int y0 = std::max(0, int(std::floor(rect.y))), y1 = std::min(H, int(std::ceil(rect.y + rect.height)));
      for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
        const double expect = 255 * (1 - truth(rect, q, x, y));
        const int got = black[(std::size_t(y) * W + x) * 4];
        const int e = int(std::lround(std::abs(got - expect)));
        worst = std::max(worst, e);
        if (e > 25) { std::fprintf(stderr, "FAIL figura %d pixel %d,%d: %d frente a %.1f\n", n, x, y, got, expect); ++failures; }
        ++checked;
      }
    }
  }
  std::printf("azar: 400 figuras, %d pixeles contra la verdad, error maximo %d de 255\n", checked, worst);

  // 3. Simetria.
  {
    const p::Radii q{14, 7, 4, 9, 22, 12, 0, 0};
    const p::Rect rect{20, 15, 100, 80};
    const p::Radii mirror_x{q.top_right_x, q.top_right_y, q.top_left_x, q.top_left_y, q.bottom_left_x, q.bottom_left_y, q.bottom_right_x, q.bottom_right_y};
    const p::Radii mirror_y{q.bottom_left_x, q.bottom_left_y, q.bottom_right_x, q.bottom_right_y, q.top_right_x, q.top_right_y, q.top_left_x, q.top_left_y};
    const auto a = paint({white, p::Fill{rect, q, {.2f, .4f, .8f, 1}}}, false);
    const auto bx = paint({white, p::Fill{{float(W) - rect.x - rect.width, rect.y, rect.width, rect.height}, mirror_x, {.2f, .4f, .8f, 1}}}, false);
    const auto by = paint({white, p::Fill{{rect.x, float(H) - rect.y - rect.height, rect.width, rect.height}, mirror_y, {.2f, .4f, .8f, 1}}}, false);
    bool same_x = true, same_y = true;
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) for (int c = 0; c < 4; ++c) {
      same_x &= a[(std::size_t(y) * W + x) * 4 + c] == bx[(std::size_t(y) * W + (W - 1 - x)) * 4 + c];
      same_y &= a[(std::size_t(y) * W + x) * 4 + c] == by[(std::size_t(H - 1 - y) * W + x) * 4 + c];
    }
    require(same_x, "reflejo horizontal");
    require(same_y, "reflejo vertical");
  }
  // 4. Una esquina circular sola frente al radio uniforme.
  {
    const p::Rect rect{10.25f, 10.5f, 80, 60};
    const auto one = paint({white, p::Fill{rect, {10, 10, 0, 0, 0, 0, 0, 0}, {.9f, .1f, .1f, 1}}}, false);
    const auto all = paint({white, p::Fill{rect, {10, 10, 10, 10, 10, 10, 10, 10}, {.9f, .1f, .1f, 1}}}, false);
    bool same = true;
    for (int y = 10; y < 22; ++y) for (int x = 10; x < 22; ++x) for (int c = 0; c < 4; ++c)
      same &= one[(std::size_t(y) * W + x) * 4 + c] == all[(std::size_t(y) * W + x) * 4 + c];
    require(same, "esquina circular sola igual que el radio uniforme");
  }
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::printf("ok relleno eliptico\n");
  return 0;
}
