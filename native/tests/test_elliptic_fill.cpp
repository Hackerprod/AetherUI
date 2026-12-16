// Render propio, T4.2 primer paso: relleno de color con radios por esquina y
// elipticos. Esta prueba fija:
//  1. que el rasterizado rapido (tramos) y el oraculo pixel a pixel dan los
//     mismos bytes en 400 figuras al azar, con coordenadas fraccionarias, radios
//     reducidos por la regla de CSS y colores translucidos;
//  2. que la cobertura de cada pixel esta a menos de 1/10 de la verdadera
//     (calculada aparte con 128 x 128 muestras por pixel);
//  3. que reflejar la figura en horizontal o en vertical refleja el cuadro byte
//     a byte;
//  4. que una esquina circular sola pinta lo mismo que un radio uniforme en esa
//     esquina.
//  5. (T4.2, segundo paso) que un recorte con radios por esquina recorta lo
//     mismo que esa forma: 200 recortes al azar sobre un relleno opaco que tapa
//     todo, contra la verdad; y que relleno y recorte combinados (eliptico bajo
//     uniforme, uniforme bajo eliptico, eliptico bajo eliptico, degradado y
//     sombra rectangular bajo eliptico) dan los mismos bytes por tramos y por
//     oraculo, y la cobertura de la interseccion contra la verdad.
//  6. (T4.2, tercer paso) que un degradado con radios por esquina da los mismos
//     bytes por tramos y por oraculo en 200 degradados al azar (direccion,
//     paradas duras, transparencia, solo o bajo un recorte uniforme o
//     eliptico), y que su cobertura es la de la forma: un degradado de un solo
//     color opaco contra la verdad.
//  7. (T4.2, cuarto paso) que un trazo con radios por esquina da los mismos
//     bytes por tramos y por oraculo (solo o bajo recorte), que su cobertura es
//     la de la corona entre la figura exterior (radios mas medio grosor) y la
//     interior (radios menos medio grosor, nunca negativos), y que se rechaza
//     justo cuando las esquinas interiores no caben en el hueco.
//  8. (T4.2, quinto paso) que un borde por lado con radios (grosor y color
//     distintos por lado, alguno a 0) da los mismos bytes por tramos y por
//     oraculo, que su cobertura es la del anillo entre la figura exterior y la
//     interior de CSS (radio menos grosor del lado), que los cuatro lados
//     pintados por separado suman el anillo entero (ni huecos ni solapes en el
//     reparto), y que en una esquina curva el reparto sigue la diagonal de la
//     esquina exterior a la interior.
//  9. (T4.2, sexto paso) que el coste de un borde por lado cobra como muestreados
//     solo los pixeles que lo son: quick_border_pixels cuenta exactamente los
//     pixeles enteros que el hueco salta o que son interior de banda de un lado
//     solido o ausente (contados uno a uno), y en cada uno de esos las 256
//     muestras son de ese lado, tanto para la pasada por tramos
//     (uniform_border_owner) como para el oraculo (owner y rounded_border_owner).
// Mutaciones comprobadas a mano: cambiar el orden de las esquinas, usar el radio
// horizontal en el eje vertical, o recortar mal el tramo central hacen fallar
// esta prueba.
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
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
struct Shape {
  double l, t, r, b, cx[4], cy[4], rx[4], ry[4];
  Shape(const p::Rect& rect, const p::Radii& q)
      : l(rect.x), t(rect.y), r(double(rect.x) + rect.width), b(double(rect.y) + rect.height),
        cx{l + q.top_left_x, r - q.top_right_x, r - q.bottom_right_x, l + q.bottom_left_x},
        cy{t + q.top_left_y, t + q.top_right_y, b - q.bottom_right_y, b - q.bottom_left_y},
        rx{q.top_left_x, q.top_right_x, q.bottom_right_x, q.bottom_left_x},
        ry{q.top_left_y, q.top_right_y, q.bottom_right_y, q.bottom_left_y} {}
  bool inside(double px, double py) const {
    if (px < l || px > r || py < t || py > b) return false;
    static constexpr int sx[4] = {-1, 1, 1, -1}, sy[4] = {-1, -1, 1, 1};
    for (int k = 0; k < 4; ++k) {
      const double dx = (px - cx[k]) * sx[k], dy = (py - cy[k]) * sy[k];
      if (dx > 0 && dy > 0 && (dx / rx[k]) * (dx / rx[k]) + (dy / ry[k]) * (dy / ry[k]) > 1) return false;
    }
    return true;
  }
};
// Cobertura de la interseccion de una o dos figuras con n x n muestras.
double truth(const Shape& a, int x, int y, const Shape* b = nullptr, int n = 256) {
  long in = 0;
  for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) {
    const double px = x + (i + .5) / n, py = y + (j + .5) / n;
    in += a.inside(px, py) && (!b || b->inside(px, py));
  }
  return double(in) / (double(n) * n);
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
      const Shape shape_truth(rect, q);
      const int x0 = std::max(0, int(std::floor(rect.x))), x1 = std::min(W, int(std::ceil(rect.x + rect.width)));
      const int y0 = std::max(0, int(std::floor(rect.y))), y1 = std::min(H, int(std::ceil(rect.y + rect.height)));
      for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
        const double expect = 255 * (1 - truth(shape_truth, x, y, nullptr, 128));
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
  // 5. Recortes con radios por esquina.
  {
    const auto random_radii = [&](const p::Rect& rect) {
      p::Radii q{};
      for (float* v : {&q.top_left_x, &q.top_left_y, &q.top_right_x, &q.top_right_y, &q.bottom_right_x, &q.bottom_right_y, &q.bottom_left_x, &q.bottom_left_y})
        *v = u(rng) < .2f ? 0.f : u(rng) * 60;
      fit(q, rect.width, rect.height);
      if (q.top_left_x == q.top_right_x && q.top_left_x == q.bottom_left_x && q.top_left_y == q.top_left_x) q.top_left_x *= .5f;  // siempre desigual
      return q;
    };
    const auto random_rect = [&] {
      return p::Rect{float(std::floor(u(rng) * 400) / 8 - 10), float(std::floor(u(rng) * 300) / 8 - 8), 20 + u(rng) * 110, 16 + u(rng) * 90};
    };
    const p::Radii none{};
    const p::Rect frame{0, 0, W, H};
    int clip_checked = 0, clip_worst = 0, mixed = 0;
    const auto against_truth = [&](const std::vector<std::uint8_t>& img, const p::Rect& r1, const p::Radii& q1, const p::Rect& r2, const p::Radii& q2, const char* what, int n) {
      const int x0 = std::max(0, int(std::floor(std::max(r1.x, r2.x)))), x1 = std::min(W, int(std::ceil(std::min(r1.x + r1.width, r2.x + r2.width))));
      const int y0 = std::max(0, int(std::floor(std::max(r1.y, r2.y)))), y1 = std::min(H, int(std::ceil(std::min(r1.y + r1.height, r2.y + r2.height))));
      const Shape s1(r1, q1), s2(r2, q2);
      for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
        const double expect = 255 * (1 - truth(s1, x, y, &s2, 64));
        const int got = img[(std::size_t(y) * W + x) * 4];
        const int e = int(std::lround(std::abs(got - expect)));
        clip_worst = std::max(clip_worst, e);
        if (e > 25) { std::fprintf(stderr, "FAIL %s %d pixel %d,%d: %d frente a %.1f\n", what, n, x, y, got, expect); ++failures; }
        ++clip_checked;
      }
    };
    for (int n = 0; n < 200; ++n) {
      const p::Rect c = random_rect();
      const p::Radii q = random_radii(c);
      // 5a. Recorte solo, sobre un relleno opaco que tapa todo el cuadro.
      const auto fast = paint({white, p::PushClip{c, q}, p::Fill{frame, none, {0, 0, 0, 1}}, p::PopClip{}}, false);
      const auto ref = paint({white, p::PushClip{c, q}, p::Fill{frame, none, {0, 0, 0, 1}}, p::PopClip{}}, true);
      if (fast != ref) { std::fprintf(stderr, "FAIL recorte %d: tramos y oraculo difieren\n", n); ++failures; }
      if (n % 4 == 0) against_truth(fast, c, q, frame, none, "recorte", n);
      // 5b. Una figura dentro: eliptica, uniforme, o eliptica bajo recorte uniforme.
      const p::Rect f = random_rect();
      const int kind = n % 3;
      p::Radii fq = kind == 1 ? p::Radii{} : random_radii(f);
      if (kind == 1) { const float r = std::min(f.width, f.height) * .5f * u(rng); fq = {r, r, r, r, r, r, r, r}; }
      p::Radii cq = q;
      if (kind == 2) { const float r = std::min(c.width, c.height) * .5f * u(rng); cq = {r, r, r, r, r, r, r, r}; }
      const p::Color color{0, 0, 0, n % 2 ? 1.f : .5f};
      const std::vector<p::Command> list{white, p::PushClip{c, cq}, p::Fill{f, fq, color}, p::PopClip{}};
      const auto a = paint(list, false), b = paint(list, true);
      if (a != b) { std::fprintf(stderr, "FAIL figura bajo recorte %d (tipo %d): tramos y oraculo difieren\n", n, kind); ++failures; }
      if (n % 2 && n % 5 == 1) against_truth(a, f, fq, c, cq, "figura bajo recorte", n);
      ++mixed;
    }
    // 5c. Degradado, sombra rectangular y trazo uniforme bajo un recorte eliptico.
    {
      const p::Rect c{12.5f, 9.25f, 120, 90};
      const p::Radii q{40, 20, 8, 30, 24, 24, 0, 0};
      p::LinearGradientFill g{};
      g.rect = {0, 0, W, H}; g.gradient_rect = g.rect; g.direction_x = 0.95782629f; g.direction_y = 0.28734789f; g.opacity = 1;
      g.stops = {{0, {1, 0, 0, 1}}, {.4f, {0, 1, 0, .6f}}, {1, {0, 0, 1, 1}}};
      const std::vector<p::Command> grad{white, p::PushClip{c, q}, g, p::PopClip{}};
      require(paint(grad, false) == paint(grad, true), "degradado bajo recorte eliptico: tramos y oraculo");
      const std::vector<p::Command> stroke{white, p::PushClip{c, q}, p::Stroke{{20, 15, 100, 70}, {6, 6, 6, 6, 6, 6, 6, 6}, 3, {0, 0, 0, 1}}, p::PopClip{}};
      require(paint(stroke, false) == paint(stroke, true), "trazo bajo recorte eliptico: tramos y oraculo");
      // Fuera de la forma del recorte no se pinta nada: la esquina arriba a la izquierda queda blanca.
      const auto img = paint(grad, false);
      require(img[(std::size_t(10) * W + 14) * 4] == 255 && img[(std::size_t(10) * W + 14) * 4 + 1] == 255, "degradado recortado en la esquina");
    }
    std::printf("recortes: 200 recortes y %d figuras dentro, %d pixeles contra la verdad, error maximo %d de 255\n", mixed, clip_checked, clip_worst);
  }
  // 6. Degradados con radios por esquina.
  {
    const auto radii_for = [&](const p::Rect& rect) {
      p::Radii q{};
      for (float* v : {&q.top_left_x, &q.top_left_y, &q.top_right_x, &q.top_right_y, &q.bottom_right_x, &q.bottom_right_y, &q.bottom_left_x, &q.bottom_left_y})
        *v = u(rng) < .2f ? 0.f : u(rng) * 60;
      fit(q, rect.width, rect.height);
      if (q.top_left_x == q.top_right_x && q.top_left_x == q.bottom_left_x && q.top_left_y == q.top_left_x) q.top_left_x *= .5f;
      return q;
    };
    const auto rect_for = [&] {
      return p::Rect{float(std::floor(u(rng) * 400) / 8 - 10), float(std::floor(u(rng) * 300) / 8 - 8), 20 + u(rng) * 110, 16 + u(rng) * 90};
    };
    const auto gradient_for = [&](const p::Rect& rect, const p::Radii& q, int n) {
      p::LinearGradientFill g{};
      g.rect = rect; g.radii = q; g.opacity = n % 5 == 0 ? .7f : 1;
      g.gradient_rect = rect;
      // Direcciones alineadas (vertical, horizontal) y oblicuas.
      const int kind = n % 4;
      double dx = kind == 0 ? 0 : kind == 1 ? 1 : u(rng) * 2 - 1, dy = kind == 0 ? 1 : kind == 1 ? 0 : u(rng) * 2 - 1;
      if (kind >= 2 && std::abs(dx) + std::abs(dy) < .1) dx = .6, dy = .8;
      const double len = std::sqrt(dx * dx + dy * dy);
      g.direction_x = float(dx / len); g.direction_y = float(dy / len);
      const float mid = .2f + .6f * u(rng);
      g.stops = {{0, {u(rng), u(rng), u(rng), 1}}, {mid, {u(rng), u(rng), u(rng), n % 3 ? 1.f : .4f}}};
      if (n % 2) g.stops.push_back({mid, {u(rng), u(rng), u(rng), 1}});  // parada dura
      g.stops.push_back({1, {u(rng), u(rng), u(rng), 1}});
      return g;
    };
    int grads = 0, grad_checked = 0, grad_worst = 0;
    for (int n = 0; n < 200; ++n) {
      const p::Rect rect = rect_for();
      const p::Radii q = radii_for(rect);
      const auto g = gradient_for(rect, q, n);
      std::vector<p::Command> list{white};
      const int under = n % 3;  // 0 solo, 1 bajo recorte uniforme, 2 bajo recorte eliptico
      if (under) {
        const p::Rect c = rect_for();
        p::Radii cq = radii_for(c);
        if (under == 1) { const float r = std::min(c.width, c.height) * .5f * u(rng); cq = {r, r, r, r, r, r, r, r}; }
        list.push_back(p::PushClip{c, cq});
      }
      list.push_back(g);
      if (under) list.push_back(p::PopClip{});
      if (paint(list, false) != paint(list, true)) { std::fprintf(stderr, "FAIL degradado %d (recorte %d): tramos y oraculo difieren\n", n, under); ++failures; }
      ++grads;
      if (n % 5 == 0) {
        // Un solo color negro opaco: la cobertura es la de la forma.
        p::LinearGradientFill black = g;
        black.opacity = 1; black.stops = {{0, {0, 0, 0, 1}}, {1, {0, 0, 0, 1}}};
        const auto img = paint({white, black}, false);
        const Shape truth_shape(rect, q);
        const int x0 = std::max(0, int(std::floor(rect.x))), x1 = std::min(W, int(std::ceil(rect.x + rect.width)));
        const int y0 = std::max(0, int(std::floor(rect.y))), y1 = std::min(H, int(std::ceil(rect.y + rect.height)));
        for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
          const double expect = 255 * (1 - truth(truth_shape, x, y, nullptr, 64));
          const int got = img[(std::size_t(y) * W + x) * 4];
          const int e = int(std::lround(std::abs(got - expect)));
          grad_worst = std::max(grad_worst, e);
          if (e > 25) { std::fprintf(stderr, "FAIL degradado %d pixel %d,%d: %d frente a %.1f\n", n, x, y, got, expect); ++failures; }
          ++grad_checked;
        }
      }
    }
    // Fuera de la esquina recortada no se pinta: con radio 40 arriba a la izquierda
    // el pixel 1,1 del degradado queda blanco y el centro no.
    {
      p::LinearGradientFill g{};
      g.rect = {0, 0, 100, 80}; g.gradient_rect = g.rect; g.radii = {40, 30, 4, 4, 0, 0, 10, 20};
      g.direction_x = 0; g.direction_y = 1; g.opacity = 1;
      g.stops = {{0, {1, 0, 0, 1}}, {1, {0, 0, 1, 1}}};
      const auto img = paint({white, g}, false);
      require(img[(std::size_t(1) * W + 1) * 4] == 255 && img[(std::size_t(1) * W + 1) * 4 + 1] == 255, "degradado eliptico: esquina sin pintar");
      require(img[(std::size_t(40) * W + 50) * 4 + 1] == 0, "degradado eliptico: centro pintado");
    }
    std::printf("degradados: %d degradados, %d pixeles contra la verdad, error maximo %d de 255\n", grads, grad_checked, grad_worst);
  }
  // 7. Trazos con radios por esquina.
  {
    const auto status_of = [](std::vector<p::Command> commands) {
      FrameStore store;
      if (store.resize({W, H, 1}) != FrameStatus::ok) std::exit(1);
      auto prepared = p::prepare(p::Snapshot{std::move(commands)});
      if (!std::holds_alternative<p::PreparedFrame>(prepared)) std::exit(1);
      return s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, false);
    };
    int strokes = 0, refused = 0, stroke_checked = 0, stroke_worst = 0;
    for (int n = 0; n < 240; ++n) {
      const p::Rect rect{float(std::floor(u(rng) * 400) / 8 - 10), float(std::floor(u(rng) * 300) / 8 - 8), 20 + u(rng) * 110, 16 + u(rng) * 90};
      p::Radii q{};
      for (float* v : {&q.top_left_x, &q.top_left_y, &q.top_right_x, &q.top_right_y, &q.bottom_right_x, &q.bottom_right_y, &q.bottom_left_x, &q.bottom_left_y})
        *v = u(rng) < .2f ? 0.f : u(rng) * 60;
      fit(q, rect.width, rect.height);
      if (q.top_left_x == q.top_right_x && q.top_left_x == q.bottom_left_x && q.top_left_y == q.top_left_x) q.top_left_x *= .5f;
      const float width = n % 7 == 0 ? .5f + u(rng) : 1 + u(rng) * 11;
      const double half = width / 2.0;
      // Figuras esperadas, calculadas aqui por su cuenta.
      const double rx[4] = {q.top_left_x, q.top_right_x, q.bottom_right_x, q.bottom_left_x}, ry[4] = {q.top_left_y, q.top_right_y, q.bottom_right_y, q.bottom_left_y};
      double ox[4]{}, oy[4]{}, ix[4]{}, iy[4]{};
      for (int k = 0; k < 4; ++k) if (rx[k] > 0 && ry[k] > 0) { ox[k] = rx[k] + half; oy[k] = ry[k] + half; ix[k] = std::max(rx[k] - half, 0.0); iy[k] = std::max(ry[k] - half, 0.0); }
      const double iw = rect.width - width, ih = rect.height - width;
      const bool hole = iw > 0 && ih > 0;
      const bool fits = !hole || (ix[0] + ix[1] <= iw * (1 + 1e-5) && ix[3] + ix[2] <= iw * (1 + 1e-5) && iy[0] + iy[3] <= ih * (1 + 1e-5) && iy[1] + iy[2] <= ih * (1 + 1e-5));
      const p::Color color{0, 0, 0, n % 2 ? 1.f : .45f};
      const p::Stroke stroke{rect, q, width, color};
      const auto result = status_of({white, stroke});
      if (!fits) {
        if (result.status != s::Status::unsupported || result.refused != resolved::Refusal::radii) { std::fprintf(stderr, "FAIL trazo %d: esquinas interiores que no caben y no se rechaza\n", n); ++failures; }
        ++refused;
        continue;
      }
      if (result.status != s::Status::ok) { std::fprintf(stderr, "FAIL trazo %d rechazado: %s\n", n, resolved::refusal_name(result.refused)); ++failures; continue; }
      ++strokes;
      std::vector<p::Command> list{white};
      const int under = n % 3;
      if (under) {
        const p::Rect c{float(std::floor(u(rng) * 200) / 8), float(std::floor(u(rng) * 150) / 8), 60 + u(rng) * 90, 50 + u(rng) * 60};
        p::Radii cq{};
        if (under == 1) { const float r = std::min(c.width, c.height) * .5f * u(rng); cq = {r, r, r, r, r, r, r, r}; }
        else { cq = {12, 6, 3, 9, 20, 14, 0, 0}; fit(cq, c.width, c.height); }
        list.push_back(p::PushClip{c, cq});
      }
      list.push_back(stroke);
      if (under) list.push_back(p::PopClip{});
      if (paint(list, false) != paint(list, true)) { std::fprintf(stderr, "FAIL trazo %d (recorte %d): tramos y oraculo difieren\n", n, under); ++failures; }
      if (n % 6 == 1 || n % 6 == 2) {
        // Sin recorte (n % 6 == 1) o bajo el recorte eliptico de esta vuelta (n % 6 == 2).
        const p::PushClip* clip = n % 6 == 2 ? &std::get<p::PushClip>(list[1]) : nullptr;
        std::vector<p::Command> black{white};
        if (clip) black.push_back(*clip);
        black.push_back(p::Stroke{rect, q, width, {0, 0, 0, 1}});
        if (clip) black.push_back(p::PopClip{});
        const auto img = paint(black, false);
        const std::optional<Shape> clip_shape = clip ? std::optional<Shape>(Shape(clip->rect, clip->radii)) : std::nullopt;
        const p::Rect outer_rect{float(rect.x - half), float(rect.y - half), float(rect.width + width), float(rect.height + width)};
        const p::Radii outer_q{float(ox[0]), float(oy[0]), float(ox[1]), float(oy[1]), float(ox[2]), float(oy[2]), float(ox[3]), float(oy[3])};
        const Shape outer_shape(outer_rect, outer_q);
        const p::Rect inner_rect{float(rect.x + half), float(rect.y + half), float(iw), float(ih)};
        const p::Radii inner_q{float(ix[0]), float(iy[0]), float(ix[1]), float(iy[1]), float(ix[2]), float(iy[2]), float(ix[3]), float(iy[3])};
        const Shape inner_shape(inner_rect, inner_q);
        const int x0 = std::max(0, int(std::floor(outer_rect.x))), x1 = std::min(W, int(std::ceil(outer_rect.x + outer_rect.width)));
        const int y0 = std::max(0, int(std::floor(outer_rect.y))), y1 = std::min(H, int(std::ceil(outer_rect.y + outer_rect.height)));
        for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
          const Shape* cs = clip_shape ? &*clip_shape : nullptr;
          const double cover = truth(outer_shape, x, y, cs, 64) - (hole ? truth(inner_shape, x, y, cs, 64) : 0);
          const double expect = 255 * (1 - cover);
          const int got = img[(std::size_t(y) * W + x) * 4];
          const int e = int(std::lround(std::abs(got - expect)));
          stroke_worst = std::max(stroke_worst, e);
          if (e > 25) { std::fprintf(stderr, "FAIL trazo %d pixel %d,%d: %d frente a %.1f\n", n, x, y, got, expect); ++failures; }
          ++stroke_checked;
        }
      }
    }
    // Recorte cuyas esquinas pisan las esquinas interiores del trazo: la corona
    // bajo el recorte es exterior menos interior, las dos cortadas por el recorte.
    {
      const p::Rect rect{20.5f, 14.25f, 110, 90};
      const p::Radii q{44, 36, 10, 30, 30, 40, 0, 0};
      const float width = 8;
      const p::PushClip clip{{26, 20, 100, 80}, {40, 34, 20, 20, 26, 30, 6, 6}};
      const std::vector<p::Command> list{white, clip, p::Stroke{rect, q, width, {0, 0, 0, 1}}, p::PopClip{}};
      const auto img = paint(list, false);
      require(img == paint(list, true), "trazo bajo recorte que pisa sus esquinas: tramos y oraculo");
      const Shape outer_shape({16.5f, 10.25f, 118, 98}, {48, 40, 14, 34, 34, 44, 0, 0});
      const Shape inner_shape({24.5f, 18.25f, 102, 82}, {40, 32, 6, 26, 26, 36, 0, 0});
      const Shape clip_shape(clip.rect, clip.radii);
      for (int y = 10; y < 110; ++y) for (int x = 16; x < 135; ++x) {
        const double cover = truth(outer_shape, x, y, &clip_shape, 64) - truth(inner_shape, x, y, &clip_shape, 64);
        const int e = int(std::lround(std::abs(img[(std::size_t(y) * W + x) * 4] - 255 * (1 - cover))));
        stroke_worst = std::max(stroke_worst, e);
        if (e > 25) { std::fprintf(stderr, "FAIL trazo bajo recorte pixel %d,%d\n", x, y); ++failures; }
        ++stroke_checked;
      }
    }
    require(strokes > 150 && refused > 0, "hay trazos aceptados y rechazados");
    std::printf("trazos: %d trazos y %d rechazados, %d pixeles contra la verdad, error maximo %d de 255\n", strokes, refused, stroke_checked, stroke_worst);
  }
  // 8. Bordes por lado con radios.
  {
    const auto status_of = [](std::vector<p::Command> commands) {
      FrameStore store;
      if (store.resize({W, H, 1}) != FrameStatus::ok) std::exit(1);
      auto prepared = p::prepare(p::Snapshot{std::move(commands)});
      if (!std::holds_alternative<p::PreparedFrame>(prepared)) std::exit(1);
      return s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, false);
    };
    int groups = 0, group_refused = 0, border_checked = 0, border_worst = 0, partition_worst = 0;
    const p::Color side_colors[4] = {{.8f, .1f, .1f, 1}, {.1f, .7f, .2f, 1}, {.1f, .2f, .9f, 1}, {.6f, .5f, .1f, 1}};
    for (int n = 0; n < 160; ++n) {
      const p::Rect outer{float(std::floor(u(rng) * 400) / 8 - 10), float(std::floor(u(rng) * 300) / 8 - 8), 24 + u(rng) * 110, 20 + u(rng) * 90};
      double t[4];
      for (double& v : t) v = u(rng) < .25f ? 0 : std::floor(u(rng) * 96) / 8;
      if (t[0] + t[1] + t[2] + t[3] == 0) t[n % 4] = 3;
      const p::Rect inner{float(outer.x + t[3]), float(outer.y + t[0]), float(outer.width - t[1] - t[3]), float(outer.height - t[0] - t[2])};
      p::Radii q{};
      for (float* v : {&q.top_left_x, &q.top_left_y, &q.top_right_x, &q.top_right_y, &q.bottom_right_x, &q.bottom_right_y, &q.bottom_left_x, &q.bottom_left_y})
        *v = u(rng) < .15f ? 0.f : u(rng) * 60;
      fit(q, outer.width, outer.height);
      // Radios interiores de CSS: el exterior menos el grosor del lado de ese eje.
      const auto in = [](float r, double w) { return float(std::max(0.0, double(r) - w)); };
      const p::Radii iq{in(q.top_left_x, t[3]), in(q.top_left_y, t[0]), in(q.top_right_x, t[1]), in(q.top_right_y, t[0]),
                        in(q.bottom_right_x, t[1]), in(q.bottom_right_y, t[2]), in(q.bottom_left_x, t[3]), in(q.bottom_left_y, t[2])};
      const auto group_of = [&](int only, bool translucent) {
        p::BorderGroup g{outer, inner, q, iq, {}};
        for (int k = 0; k < 4; ++k) {
          p::Color c = only < 0 ? side_colors[k] : p::Color{0, 0, 0, k == only ? 1.f : 0.f};
          if (translucent && only < 0) c.a = k % 2 ? .55f : .8f;
          g.sides[std::size_t(k)] = {true, AETHER_BORDER_STYLE_SOLID, c};
        }
        return g;
      };
      // Un radio interior que se queda en 0 porque el lado es mas grueso no
      // deja sitio al vecino: entonces no cabe y se rechaza.
      const double iw = inner.width, ih = inner.height, slack = 1 + 1e-5;
      const bool hole_ok = iw > 0 && ih > 0;
      const bool fits = hole_ok && iq.top_left_x + iq.top_right_x <= iw * slack && iq.bottom_left_x + iq.bottom_right_x <= iw * slack &&
                        iq.top_left_y + iq.bottom_left_y <= ih * slack && iq.top_right_y + iq.bottom_right_y <= ih * slack;
      if (!fits) {
        const auto result = status_of({white, group_of(-1, false)});
        const bool expected = result.status == s::Status::unsupported &&
                              result.refused == (hole_ok ? resolved::Refusal::border_radii : resolved::Refusal::coordinates);
        if (!expected) { std::fprintf(stderr, "FAIL borde %d: hueco que no admite sus radios y no se rechaza (%s)\n", n, resolved::refusal_name(result.refused)); ++failures; }
        ++group_refused;
        continue;
      }
      ++groups;
      const std::vector<p::Command> colored{white, group_of(-1, n % 3 == 0)};
      if (paint(colored, false) != paint(colored, true)) { std::fprintf(stderr, "FAIL borde %d: tramos y oraculo difieren\n", n); ++failures; }
      if (n % 4 == 1) {
        // Todo negro contra la verdad, y cada lado por separado suma el anillo.
        const auto all_black = [&] { auto g = group_of(0, false); for (auto& side : g.sides) side.color = {0, 0, 0, 1}; return g; }();
        const auto img = paint({white, all_black}, false);
        std::vector<std::vector<std::uint8_t>> sides;
        for (int k = 0; k < 4; ++k) sides.push_back(paint({white, group_of(k, false)}, false));
        const Shape outer_shape(outer, q);
        const bool hole = inner.width > 0 && inner.height > 0;
        const Shape inner_shape(inner, iq);
        const int x0 = std::max(0, int(std::floor(outer.x))), x1 = std::min(W, int(std::ceil(outer.x + outer.width)));
        const int y0 = std::max(0, int(std::floor(outer.y))), y1 = std::min(H, int(std::ceil(outer.y + outer.height)));
        for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
          const std::size_t at = (std::size_t(y) * W + x) * 4;
          const double cover = truth(outer_shape, x, y, nullptr, 64) - (hole ? truth(inner_shape, x, y, nullptr, 64) : 0);
          const int e = int(std::lround(std::abs(img[at] - 255 * (1 - cover))));
          border_worst = std::max(border_worst, e);
          if (e > 25) { std::fprintf(stderr, "FAIL borde %d pixel %d,%d: %d frente a %.1f\n", n, x, y, img[at], 255 * (1 - cover)); ++failures; }
          int parts = 0;
          for (const auto& side : sides) parts += 255 - side[at];
          const int pe = std::abs(parts - (255 - img[at]));
          partition_worst = std::max(partition_worst, pe);
          if (pe > 3) { std::fprintf(stderr, "FAIL borde %d pixel %d,%d: los lados suman %d y el anillo %d\n", n, x, y, parts, 255 - img[at]); ++failures; }
          ++border_checked;
        }
      }
    }
    // Reparto en una esquina curva: arriba 20, izquierda 10, radio 40. La
    // diagonal va de (10,10) a (20,30) y sigue dentro de la caja interior.
    {
      const p::Rect outer{10, 10, 100, 80}, inner{20, 30, 86, 52};
      const p::Radii q{40, 40, 40, 40, 40, 40, 40, 40}, iq{30, 20, 36, 20, 36, 32, 30, 32};
      p::BorderGroup g{outer, inner, q, iq, {}};
      g.sides[0] = {true, AETHER_BORDER_STYLE_SOLID, {1, 0, 0, 1}};
      g.sides[1] = {true, AETHER_BORDER_STYLE_SOLID, {0, 1, 0, 1}};
      g.sides[2] = {true, AETHER_BORDER_STYLE_SOLID, {0, 0, 0, 1}};
      g.sides[3] = {true, AETHER_BORDER_STYLE_SOLID, {0, 0, 1, 1}};
      const auto img = paint({white, g}, false);
      require(img == paint({white, g}, true), "esquina curva: tramos y oraculo");
      const auto at = [&](int x, int y) { return img.data() + (std::size_t(y) * W + x) * 4; };
      const auto is = [&](int x, int y, int b, int gg, int r) { const auto* px = at(x, y); return px[0] == b && px[1] == gg && px[2] == r && px[3] == 255; };
      require(is(24, 33, 0, 0, 255), "a la derecha de la diagonal, dentro de la caja interior: lado de arriba");
      require(is(21, 40, 255, 0, 0), "a la izquierda de la diagonal, dentro de la caja interior: lado izquierdo");
      require(is(60, 15, 0, 0, 255), "banda de arriba");
      require(is(13, 60, 255, 0, 0), "banda izquierda");
      require(is(60, 60, 255, 255, 255), "el hueco no se pinta");
      require(is(11, 11, 255, 255, 255), "fuera de la esquina exterior no se pinta");
    }
    require(groups > 100 && group_refused > 0, "hay bordes aceptados y rechazados");
    // Un lado discontinuo con radios se pinta desde el octavo paso (su reparto
    // lo comprueba aether.rounded-dash).
    {
      p::BorderGroup g{{10, 10, 60, 40}, {14, 14, 52, 32}, {8, 8, 8, 8, 8, 8, 8, 8}, {4, 4, 4, 4, 4, 4, 4, 4}, {}};
      for (auto& side : g.sides) side = {true, AETHER_BORDER_STYLE_SOLID, {0, 0, 0, 1}};
      g.sides[2].style = AETHER_BORDER_STYLE_DASHED;
      const auto result = status_of({white, g});
      require(result.status == s::Status::ok, "discontinuo con radios pintado");
    }
    std::printf("bordes por lado: %d grupos y %d rechazados, %d pixeles contra la verdad, error maximo %d de 255, reparto %d\n", groups, group_refused, border_checked, border_worst, partition_worst);
  }
  // 9. Coste de los bordes por lado.
  {
    namespace k = aether::rendering::software::render_kernel;
    namespace bm = aether::rendering::software::border_math;
    int cases = 0; std::uint64_t band_total = 0, hole_total = 0, samples = 0;
    for (int n = 0; n < 600; ++n) {
      const bool curved = n % 2 == 1;
      // Coordenadas en octavos o arbitrarias, grosores a 0, enteros o fraccionarios.
      const auto coord = [&](float scale) { return n % 3 == 0 ? u(rng) * scale : std::floor(u(rng) * scale * 8) / 8; };
      const p::Rect outer{coord(300) - 20, coord(200) - 20, 6 + coord(140), 6 + coord(100)};
      double t[4];
      for (double& v : t) v = u(rng) < .2f ? 0 : (n % 3 == 0 ? u(rng) * 14 : std::floor(u(rng) * 112) / 8);
      if (t[1] + t[3] >= outer.width - 1 || t[0] + t[2] >= outer.height - 1) continue;
      const p::Rect inner{float(outer.x + t[3]), float(outer.y + t[0]), float(outer.width - t[1] - t[3]), float(outer.height - t[0] - t[2])};
      p::Radii q{};
      if (curved) {
        for (float* v : {&q.top_left_x, &q.top_left_y, &q.top_right_x, &q.top_right_y, &q.bottom_right_x, &q.bottom_right_y, &q.bottom_left_x, &q.bottom_left_y})
          *v = u(rng) < .15f ? 0.f : u(rng) * 50;
        fit(q, outer.width, outer.height);
      }
      const auto less = [](float r, double w) { return float(std::max(0.0, double(r) - w)); };
      const p::Radii iq{less(q.top_left_x, t[3]), less(q.top_left_y, t[0]), less(q.top_right_x, t[1]), less(q.top_right_y, t[0]),
                        less(q.bottom_right_x, t[1]), less(q.bottom_right_y, t[2]), less(q.bottom_left_x, t[3]), less(q.bottom_left_y, t[2])};
      p::BorderGroup g{outer, inner, q, iq, {}};
      for (auto& side : g.sides)
        side = {u(rng) < .9f, u(rng) < .2f ? AETHER_BORDER_STYLE_DASHED : AETHER_BORDER_STYLE_SOLID, {u(rng), u(rng), u(rng), .5f + u(rng) / 2}};
      const k::Rect o = k::rect(g.outer), in = k::rect(g.inner);
      const auto oc = k::corners_of(q), ic = k::corners_of(iq);
      if (curved && !k::radii_fit(ic, in.r - in.l, in.b - in.t)) continue; // el plan lo rechaza
      const k::Rect clip{coord(300) - 30, coord(200) - 30, coord(300) + 60, coord(200) + 60};
      const auto r = n % 4 == 0 ? o : k::intersect(clip, o);
      if (k::empty(r)) continue;
      ++cases;
      std::uint64_t want = 0;
      for (int y = int(std::floor(r.t)); y < int(std::ceil(r.b)); ++y)
        for (int x = int(std::floor(r.l)); x < int(std::ceil(r.r)); ++x) {
          if (!(x >= r.l && x + 1 <= r.r && y >= r.t && y + 1 <= r.b)) continue;
          const k::Rect px{double(x), double(y), double(x) + 1, double(y) + 1};
          if (x >= in.l && x + 1 <= in.r && y >= in.t && y + 1 <= in.b && (!curved || k::outside_corners(px, in, ic))) { ++want; ++hole_total; continue; }
          const int side = k::band_side(o, in, x, y);
          if (side < 0 || (curved && !k::outside_corners(px, o, oc))) continue;
          if (g.sides[side].present && g.sides[side].style != AETHER_BORDER_STYLE_SOLID) continue;
          ++want; ++band_total;
          const double sx0 = x + .5 / 16, sx1 = x + 15.5 / 16, sy0 = y + .5 / 16, sy1 = y + 15.5 / 16;
          require(sx1 < in.l || sx0 > in.r || sy1 < in.t || sy0 > in.b, "interior de banda fuera de la caja interior");
          require(k::uniform_border_owner(g, sx0, sx1, sy0, sy1) == side, "tramos: las 256 muestras son del lado de la banda");
          for (int a = 0; a < 16; ++a)
            for (int b = 0; b < 16; ++b) {
              const double sx = x + (b + .5) / 16, sy = y + (a + .5) / 16;
              ++samples;
              if (curved) {
                require(k::corner_inside(o, oc, sx, sy), "oraculo: la muestra esta dentro de la figura exterior");
                require(k::rounded_border_owner(g, ic, sx, sy) == side, "oraculo: la muestra es del lado de la banda");
              } else require(bm::owner(g, sx, sy) == side, "oraculo: la muestra es del lado de la banda");
            }
        }
      if (k::quick_border_pixels(g, o, in, r, curved) != want) {
        std::fprintf(stderr, "FAIL coste de borde %d: cuenta %llu, uno a uno %llu\n", n, (unsigned long long)k::quick_border_pixels(g, o, in, r, curved), (unsigned long long)want);
        ++failures;
      }
    }
    require(cases > 200 && band_total > 10000 && hole_total > 10000, "hay bandas y huecos de sobra");
    std::printf("coste de bordes por lado: %d grupos, %llu pixeles de banda y %llu de hueco contados uno a uno, %llu muestras del lado esperado\n",
                cases, (unsigned long long)band_total, (unsigned long long)hole_total, (unsigned long long)samples);
  }
  // 10. Atajo de corners_area (T4.4, septimo paso): pixeles enteros dentro o
  // enteros fuera sin las 256 muestras. Igual bit a bit que contar las 256
  // muestras con corner_inside, en figuras con posiciones de 1/8, radios
  // grandes, pequenos, nulos y muy alargados, y con recortes parciales.
  {
    namespace k = s::render_kernel;
    std::mt19937 rng10(20261216);
    std::uniform_real_distribution<double> v(0, 1);
    long pixels = 0, whole = 0, none = 0, partial = 0;
    int mismatches = 0;
    for (int n = 0; n < 300; ++n) {
      const double l = std::floor(v(rng10) * 160) / 8, t = std::floor(v(rng10) * 160) / 8;
      const double w = 2 + std::floor(v(rng10) * 480) / 8, h = 2 + std::floor(v(rng10) * 480) / 8;
      p::Radii q{};
      for (float* r : {&q.top_left_x, &q.top_left_y, &q.top_right_x, &q.top_right_y, &q.bottom_right_x, &q.bottom_right_y, &q.bottom_left_x, &q.bottom_left_y}) {
        const double pick = v(rng10);
        *r = pick < .15 ? 0.f : pick < .3 ? float(v(rng10) * 2) : float(v(rng10) * 40);
      }
      fit(q, float(w), float(h));
      const k::Corners c = k::corners_of(q);
      const k::Rect original{l, t, l + w, t + h};
      // Recorte: la figura entera o una parte con bordes fraccionarios.
      k::Rect clipped = original;
      if (n % 3 == 1) clipped = k::intersect(original, {l + w / 3 + .375, t + h / 4 + .125, l + w - 1.625, t + h - .5});
      for (int y = int(std::floor(t)) - 1; y <= int(std::ceil(t + h)); ++y)
        for (int x = int(std::floor(l)) - 1; x <= int(std::ceil(l + w)); ++x) {
          std::uint64_t got_sampled = 0, want_sampled = 0;
          const double got = k::corners_area(clipped, original, c, x, y, got_sampled);
          // Referencia: el bucle de 256 muestras sin atajos.
          double want;
          const auto b = k::intersect(clipped, {double(x), double(y), double(x) + 1, double(y) + 1});
          if (k::empty(b)) want = 0;
          else if (k::outside_corners(b, original, c)) want = (b.r - b.l) * (b.b - b.t);
          else {
            ++want_sampled;
            unsigned inside = 0;
            for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx) {
              const double px = b.l + (sx + .5) * (b.r - b.l) / 16, py = b.t + (sy + .5) * (b.b - b.t) / 16;
              if (k::corner_inside(original, c, px, py)) ++inside;
            }
            want = (b.r - b.l) * (b.b - b.t) * inside / 256;
            if (inside == 256) ++whole; else if (inside == 0) ++none; else ++partial;
          }
          ++pixels;
          if (got != want || got_sampled != want_sampled) {
            if (mismatches++ < 5) std::fprintf(stderr, "FAIL corners_area figura %d pixel %d,%d: %.17g frente a %.17g\n", n, x, y, got, want);
          }
        }
    }
    require(mismatches == 0, "corners_area con atajo igual al bucle de 256 muestras");
    require(whole > 1000 && none > 1000 && partial > 1000, "hay pixeles de caja de esquina enteros dentro, enteros fuera y parciales");
    std::printf("corners_area: %ld pixeles iguales al bucle; en cajas de esquina %ld enteros dentro, %ld enteros fuera, %ld parciales\n",
                pixels, whole, none, partial);
  }
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::printf("ok relleno eliptico\n");
  return 0;
}
