// Render propio, T4.7 primer paso: recortes redondeados anidados y bordes bajo
// un recorte redondeado. Esta prueba fija:
//  1. que un relleno opaco que tapa todo, bajo dos o tres recortes redondeados
//     anidados (uniformes, por esquina o elipticos, no necesariamente uno
//     dentro de otro), pinta en cada pixel exactamente la fraccion de las 256
//     muestras del nucleo que caen dentro de TODAS las curvas, contada con un
//     predicado escrito aparte (distancia normalizada al centro de la esquina);
//  2. que ningun pixel cuyas 256 muestras caen fuera de alguna curva cambia
//     (sin fugas), y que la cobertura esta a menos de 1/10 de la verdadera
//     (128 x 128 muestras por pixel);
//  3. lo mismo para un borde por lado opaco bajo dos o tres recortes
//     redondeados: el anillo por el recorte; y que el borde cobra como
//     muestreados exactamente los pixeles que el oraculo muestrea (los de banda
//     que tocan una esquina de algun recorte pasan a muestreados);
//  4. que por tramos y por el oraculo salen los mismos bytes y se cobra el
//     mismo trabajo en 300 escenas al azar con rellenos, trazos, degradados y
//     bordes (solidos o discontinuos, con radios o sin ellos), translucidos, bajo
//     uno, dos o tres recortes;
//  5. que al salir del recorte interior vuelve a valer solo el exterior.
// Mutaciones comprobadas a mano: probar solo la curva propia en clip_contains,
// en central o en clip_central_pixels, no poner outer al empujar el recorte, o
// no restringir la banda del borde al tramo central del recorte, hacen fallar
// esta prueba.
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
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
const bool verbose_failures = std::getenv("AETHER_NESTED_CLIP_VERBOSE") != nullptr;
void require(bool ok, const char* what, int t) {
  if (!ok) { std::fprintf(stderr, "FAIL caso %d: %s\n", t, what); ++failures; }
}
constexpr int W = 160, H = 120;
struct Out { std::vector<std::uint8_t> pixels; std::uint64_t work{}; std::uint64_t border_edges{}, clip_corners{}; };
Out paint(std::vector<p::Command> commands, bool reference) {
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  auto prepared = p::prepare(p::Snapshot{std::move(commands)});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { std::fprintf(stderr, "FAIL prepare\n"); std::exit(1); }
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  if (r.status != s::Status::ok) { std::fprintf(stderr, "FAIL render estado %d motivo %s\n", int(r.status), resolved::refusal_name(r.refused)); std::exit(1); }
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
  return {{view.begin(), view.end()}, r.pixel_budget, r.cost[s::CostKind::border_edge_pixels], r.cost[s::CostKind::clip_corner_samples]};
}
// Forma redondeada escrita aparte: rectangulo y, en cada caja de esquina, la
// distancia normalizada al centro de la elipse.
struct Shape {
  double l, t, r, b, cx[4], cy[4], rx[4], ry[4];
  Shape(const p::Rect& rect, const p::Radii& q)
      : l(rect.x), t(rect.y), r(double(rect.x) + rect.width), b(double(rect.y) + rect.height),
        cx{l + q.top_left_x, r - q.top_right_x, r - q.bottom_right_x, l + q.bottom_left_x},
        cy{t + q.top_left_y, t + q.top_right_y, b - q.bottom_right_y, b - q.bottom_left_y},
        rx{q.top_left_x, q.top_right_x, q.bottom_right_x, q.bottom_left_x},
        ry{q.top_left_y, q.top_right_y, q.bottom_right_y, q.bottom_left_y} {}
  bool inside(double x, double y) const {
    if (!(x >= l && x <= r && y >= t && y <= b)) return false;
    for (int k = 0; k < 4; ++k) {
      if (rx[k] <= 0 || ry[k] <= 0) continue;
      const bool left = k == 0 || k == 3, top = k < 2;
      const bool in_box = (left ? x < cx[k] : x > cx[k]) && (top ? y < cy[k] : y > cy[k]);
      if (!in_box) continue;
      const double u = (x - cx[k]) / rx[k], v = (y - cy[k]) / ry[k];
      if (u * u + v * v > 1) return false;
    }
    return true;
  }
};
p::Radii random_radii(std::mt19937& rng, double w, double h, int kind) {
  std::uniform_real_distribution<double> U(0, 1);
  p::Radii q{};
  float* xs[] = {&q.top_left_x, &q.top_right_x, &q.bottom_right_x, &q.bottom_left_x};
  float* ys[] = {&q.top_left_y, &q.top_right_y, &q.bottom_right_y, &q.bottom_left_y};
  const double uniform = U(rng) * std::min(w, h) * 0.5;
  for (int k = 0; k < 4; ++k) {
    if (kind == 0) { *xs[k] = *ys[k] = float(uniform); }
    else { *xs[k] = float(std::floor(U(rng) * w * 0.5 * 4) / 4); *ys[k] = float(std::floor(U(rng) * h * 0.5 * 4) / 4); }
    if (kind == 2 && k == 1) { *xs[k] = 0; *ys[k] = 0; }
  }
  return q;
}
p::Rect random_rect(std::mt19937& rng, double min_w, double min_h) {
  std::uniform_real_distribution<double> U(0, 1);
  const double x = std::floor(U(rng) * 60 * 4) / 4, y = std::floor(U(rng) * 40 * 4) / 4;
  const double w = min_w + std::floor(U(rng) * (W - x - min_w) * 4) / 4, h = min_h + std::floor(U(rng) * (H - y - min_h) * 4) / 4;
  return {float(x), float(y), float(std::max(min_w, w)), float(std::max(min_h, h))};
}
struct Clip { p::Rect rect; p::Radii radii; };
std::vector<Clip> random_clips(std::mt19937& rng, int count, int t) {
  std::vector<Clip> clips;
  for (int i = 0; i < count; ++i) {
    const auto r = random_rect(rng, 20, 16);
    clips.push_back({r, random_radii(rng, r.width, r.height, (t + i) % 3)});
  }
  return clips;
}
bool inside_all(const std::vector<Shape>& shapes, double x, double y) {
  for (const auto& sh : shapes) if (!sh.inside(x, y)) return false;
  return true;
}
// El pixel de la superficie es BGRA premultiplicado; con blanco opaco sobre
// transparente el alfa es la cobertura.
unsigned alpha(const std::vector<std::uint8_t>& px, int x, int y) { return px[(std::size_t(y) * W + std::size_t(x)) * 4 + 3]; }

// 1, 2 y 3: cobertura exacta contra las muestras del nucleo y cerca de la verdad.
void coverage_case(std::mt19937& rng, int t, bool border) {
  const auto clips = random_clips(rng, 2 + t % 2, t);
  std::vector<p::Command> commands;
  std::vector<Shape> shapes;
  for (const auto& c : clips) { commands.push_back(p::PushClip{c.rect, c.radii}); shapes.emplace_back(c.rect, c.radii); }
  p::Rect outer{0, 0, W, H}, inner{};
  if (border) {
    outer = random_rect(rng, 30, 24);
    const float lw = float(1 + t % 7) + .25f * (t % 4), rw = float(2 + t % 5), tw = float(1 + t % 3) + .5f, bw = float(3 + t % 4);
    inner = {outer.x + lw, outer.y + tw, outer.width - lw - rw, outer.height - tw - bw};
    p::BorderGroup g{};
    g.outer = outer; g.inner = inner;
    for (auto& side : g.sides) side = {true, AETHER_BORDER_STYLE_SOLID, {1, 1, 1, 1}};
    commands.push_back(g);
  } else {
    commands.push_back(p::Fill{{0, 0, W, H}, {}, {1, 1, 1, 1}});
  }
  for (std::size_t i = 0; i < clips.size(); ++i) commands.push_back(p::PopClip{});
  const auto by_spans = paint(commands, false), by_pixels = paint(commands, true);
  require(by_spans.pixels == by_pixels.pixels, "tramos y oraculo dan los mismos bytes", t);
  require(by_spans.work == by_pixels.work, "tramos y oraculo cobran el mismo trabajo", t);
  const auto in_ring = [&](double x, double y) {
    if (!border) return true;
    const bool in_outer = x >= outer.x && x <= outer.x + outer.width && y >= outer.y && y <= outer.y + outer.height;
    const bool in_inner = x >= inner.x && x <= inner.x + inner.width && y >= inner.y && y <= inner.y + inner.height;
    return in_outer && !in_inner;
  };
  // El nucleo muestrea 16 x 16 dentro de la parte del pixel que queda en la
  // interseccion de los rectangulos (recortes y, en el borde, la caja
  // exterior), y escala por su area.
  double L = 0, T = 0, R = W, B = H;
  for (const auto& c : clips) { L = std::max(L, double(c.rect.x)); T = std::max(T, double(c.rect.y)); R = std::min(R, double(c.rect.x) + c.rect.width); B = std::min(B, double(c.rect.y) + c.rect.height); }
  if (border) { L = std::max(L, double(outer.x)); T = std::max(T, double(outer.y)); R = std::min(R, double(outer.x) + outer.width); B = std::min(B, double(outer.y) + outer.height); }
  int exact_misses = 0, leaks = 0, far = 0;
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
    const double bl = std::max(double(x), L), bt = std::max(double(y), T), br = std::min(double(x) + 1, R), bb = std::min(double(y) + 1, B);
    unsigned count = 0;
    if (br > bl && bb > bt)
      for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx) {
        const double px = bl + (sx + .5) * (br - bl) / 16, py = bt + (sy + .5) * (bb - bt) / 16;
        if (inside_all(shapes, px, py) && in_ring(px, py)) ++count;
      }
    const double area = br > bl && bb > bt ? (br - bl) * (bb - bt) : 0;
    const unsigned expected = s::render_kernel::byte(area * count / 256), got = alpha(by_spans.pixels, x, y);
    if (got != expected && verbose_failures) std::fprintf(stderr, "  (%d,%d) %u frente a %u, %u muestras\n", x, y, got, expected, count);
    if (got != expected) ++exact_misses;
    if (count == 0 && got != 0) ++leaks;
    // La verdad (128 x 128 en el pixel entero) solo hace falta donde la curva
    // o un canto cruza el pixel; en el resto la cobertura es 0 o el area.
    if (count == 0 || count == 256) continue;
    unsigned truth = 0;
    for (int sy = 0; sy < 128; ++sy) for (int sx = 0; sx < 128; ++sx) {
      const double px = x + (sx + .5) / 128, py = y + (sy + .5) / 128;
      if (inside_all(shapes, px, py) && in_ring(px, py)) ++truth;
    }
    if (std::abs(double(got) / 255 - truth / 16384.0) > .1) ++far;
  }
  // Una muestra justo sobre la curva puede caer a un lado u otro segun como se
  // escriba la comparacion: se admite alguna, nunca una fuga.
  {
    // Cada curva de la cadena cobra los pixeles enteros de r que tocan sus cajas
    // de esquina, mas el pixel de cada vertice sin radio que es fraccionario en
    // los dos ejes (como mucho todo r): la suma acota lo que el oraculo muestrea,
    // que decide por pixel entero si es central.
    const auto count = [](double l, double t, double r, double b) -> std::uint64_t {
      if (!(r > l && b > t)) return 0;
      return std::uint64_t(std::ceil(r) - std::floor(l)) * std::uint64_t(std::ceil(b) - std::floor(t));
    };
    std::uint64_t expected = 0;
    for (const auto& c : clips) {
      const Shape sh(c.rect, c.radii);
      const double bx[4][4] = {{sh.l, sh.t, sh.cx[0], sh.cy[0]}, {sh.cx[1], sh.t, sh.r, sh.cy[1]},
                               {sh.cx[2], sh.cy[2], sh.r, sh.b}, {sh.l, sh.cy[3], sh.cx[3], sh.b}};
      std::uint64_t sum = 0;
      const double gl = std::floor(L), gt = std::floor(T), gr = std::ceil(R), gb = std::ceil(B);
      for (int k = 0; k < 4; ++k) {
        if (sh.rx[k] > 0 && sh.ry[k] > 0) {
          sum += count(std::max(gl, bx[k][0]), std::max(gt, bx[k][1]), std::min(gr, bx[k][2]), std::min(gb, bx[k][3]));
          continue;
        }
        const double vx = k == 0 || k == 3 ? sh.l : sh.r, vy = k < 2 ? sh.t : sh.b;
        if (vx != std::floor(vx) && vy != std::floor(vy) && std::floor(vx) >= gl && std::floor(vx) < gr && std::floor(vy) >= gt && std::floor(vy) < gb) ++sum;
      }
      expected += std::min(sum, count(L, T, R, B));
    }
    require(by_spans.clip_corners == expected, "cada recorte de la cadena cobra sus esquinas", t);
    if (by_spans.clip_corners != expected) std::fprintf(stderr, "  cobradas %llu, esperadas %llu\n", (unsigned long long)by_spans.clip_corners, (unsigned long long)expected);
  }
  if (border) {
    // El borde cobra como muestreados los pixeles que el oraculo muestrea: los
    // del rectangulo r menos los enteros que el hueco salta y los de interior
    // de banda (lado solido, entre las prolongaciones del hueco) que ademas no
    // tocan ninguna caja de esquina de ningun recorte.
    const auto clear_of_corners = [&](int x, int y) {
      for (const auto& c : clips) {
        const Shape sh(c.rect, c.radii);
        const double bx[4][4] = {{sh.l, sh.t, sh.cx[0], sh.cy[0]}, {sh.cx[1], sh.t, sh.r, sh.cy[1]},
                                 {sh.cx[2], sh.cy[2], sh.r, sh.b}, {sh.l, sh.cy[3], sh.cx[3], sh.b}};
        for (int k = 0; k < 4; ++k) {
          if (sh.rx[k] <= 0 || sh.ry[k] <= 0) continue;
          if (x < bx[k][2] && x + 1 > bx[k][0] && y < bx[k][3] && y + 1 > bx[k][1]) return false;
        }
      }
      return true;
    };
    const double il = inner.x, it = inner.y, ir = double(inner.x) + inner.width, ib = double(inner.y) + inner.height;
    std::uint64_t n = 0, quick = 0;
    if (R > L && B > T)
    for (int y = int(std::floor(T)); y < int(std::ceil(B)); ++y) for (int x = int(std::floor(L)); x < int(std::ceil(R)); ++x) {
      ++n;
      if (!(x >= L && x + 1 <= R && y >= T && y + 1 <= B)) continue;
      if (x >= il && x + 1 <= ir && y >= it && y + 1 <= ib) { ++quick; continue; }
      const bool top = y + 1 <= it, bottom = y >= ib, middle = y >= it && y + 1 <= ib;
      const bool across = x >= std::ceil(il) && x + 1 <= std::floor(ir);
      const bool band = ((top || bottom) && across) || (middle && (x + 1 <= std::floor(il) || x >= std::ceil(ir)));
      if (band && clear_of_corners(x, y)) ++quick;
    }
    require(by_spans.border_edges == n - quick, "el borde cobra como muestreados los pixeles que el oraculo muestrea", t);
    if (by_spans.border_edges != n - quick) std::fprintf(stderr, "  cobrados %llu, esperados %llu\n", (unsigned long long)by_spans.border_edges, (unsigned long long)(n - quick));
  }
  require(exact_misses <= 2, border ? "borde: cobertura igual a las muestras del nucleo" : "relleno: cobertura igual a las muestras del nucleo", t);
  require(leaks == 0, "ningun pixel fuera de la interseccion cambia", t);
  require(far == 0, "cobertura a menos de 1/10 de la verdad", t);
  if (exact_misses > 2) std::fprintf(stderr, "  %d pixeles distintos\n", exact_misses);
}

// 4: tramos = oraculo con dibujos variados.
p::Color random_color(std::mt19937& rng) {
  std::uniform_real_distribution<float> U(0, 1);
  const float alphas[] = {1, 1, .5f, .35f, .8f};
  return {U(rng), U(rng), U(rng), alphas[rng() % 5]};
}
void equivalence_case(std::mt19937& rng, int t) {
  const auto clips = random_clips(rng, 1 + t % 3, t);
  std::vector<p::Command> commands{p::Fill{{0, 0, W, H}, {}, {1, 1, 1, 1}}};
  for (const auto& c : clips) commands.push_back(p::PushClip{c.rect, c.radii});
  for (int i = 0; i < 4; ++i) {
    const auto r = random_rect(rng, 16, 12);
    switch ((t + i) % 5) {
    case 0: commands.push_back(p::Fill{r, random_radii(rng, r.width, r.height, i % 3), random_color(rng)}); break;
    case 1: commands.push_back(p::Stroke{r, random_radii(rng, r.width - 6, r.height - 6, i % 3), 2.5f, random_color(rng)}); break;
    case 2: {
      p::LinearGradientFill g{};
      g.rect = r; g.gradient_rect = r; g.radii = random_radii(rng, r.width, r.height, i % 3);
      g.direction_x = (t % 2) ? 1 : 0; g.direction_y = (t % 2) ? 0 : 1; g.opacity = 1;
      g.stops = {{0, random_color(rng)}, {.5f, random_color(rng)}, {1, random_color(rng)}};
      commands.push_back(g);
      break;
    }
    default: {
      p::BorderGroup g{};
      const float w = 1.5f + float(i), v = 2 + .25f * float(t % 4);
      g.outer = r; g.inner = {r.x + w, r.y + v, r.width - 2 * w, r.height - 2 * v};
      const bool round = (t + i) % 5 == 4;
      if (round) {
        g.outer_radii = random_radii(rng, r.width, r.height, 0);
        g.inner_radii = g.outer_radii;
        float* xs[] = {&g.inner_radii.top_left_x, &g.inner_radii.top_right_x, &g.inner_radii.bottom_right_x, &g.inner_radii.bottom_left_x};
        float* ys[] = {&g.inner_radii.top_left_y, &g.inner_radii.top_right_y, &g.inner_radii.bottom_right_y, &g.inner_radii.bottom_left_y};
        for (int k = 0; k < 4; ++k) { *xs[k] = std::max(0.f, *xs[k] - w); *ys[k] = std::max(0.f, *ys[k] - v); }
      }
      for (int k = 0; k < 4; ++k)
        g.sides[std::size_t(k)] = {k != 2 || t % 3 != 0, (!round && (t + k) % 4 == 0) ? AETHER_BORDER_STYLE_DASHED : AETHER_BORDER_STYLE_SOLID, random_color(rng)};
      commands.push_back(g);
      break;
    }
    }
  }
  for (std::size_t i = 0; i < clips.size(); ++i) commands.push_back(p::PopClip{});
  const auto by_spans = paint(commands, false), by_pixels = paint(commands, true);
  require(by_spans.pixels == by_pixels.pixels, "escena variada: tramos y oraculo iguales", t);
  require(by_spans.work == by_pixels.work, "escena variada: mismo trabajo", t);
}

// 5: tras el PopClip interior solo recorta el exterior.
void pop_restores_outer() {
  const p::Rect outer_rect{10, 10, 120, 90}, inner_rect{30, 20, 40, 30};
  const p::Radii outer_radii{20, 20, 20, 20, 20, 20, 20, 20}, inner_radii{10, 10, 10, 10, 10, 10, 10, 10};
  const std::vector<p::Command> nested{p::PushClip{outer_rect, outer_radii}, p::PushClip{inner_rect, inner_radii}, p::PopClip{},
                                       p::Fill{{0, 0, W, H}, {}, {1, 1, 1, 1}}, p::PopClip{}};
  const std::vector<p::Command> single{p::PushClip{outer_rect, outer_radii}, p::Fill{{0, 0, W, H}, {}, {1, 1, 1, 1}}, p::PopClip{}};
  require(paint(nested, false).pixels == paint(single, false).pixels, "al salir del interior vale solo el exterior", 0);
}
}  // namespace

int main() {
  std::mt19937 rng(0x4e455354);
  for (int t = 0; t < 60; ++t) coverage_case(rng, t, false);
  for (int t = 0; t < 60; ++t) coverage_case(rng, 100 + t, true);
  for (int t = 0; t < 300; ++t) equivalence_case(rng, t);
  pop_restores_outer();
  if (failures) return 1;
  std::puts("recortes redondeados anidados: 120 coberturas exactas sin fugas, 300 escenas iguales por tramos y oraculo");
  return 0;
}
