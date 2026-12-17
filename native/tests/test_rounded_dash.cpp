// Render propio, T4.2 octavo paso: lados discontinuos en bordes con esquinas
// redondeadas (radios por esquina y elipticos). Esta prueba fija:
//  1. la longitud de arco de cada esquina (tabla de 33 nodos mas Gauss de 4
//     puntos) frente a una integral densa escrita aparte, con elipses de
//     alargamiento hasta 100.000 y radios hasta 8.192: error menor que 1e-6 px;
//  2. que el punto de corte de cada esquina esta sobre la recta que reparte
//     las muestras entre lados (vertice exterior a vertice interior);
//  3. que la posicion a lo largo de cada lado vale 0 en el corte de su esquina
//     inicial, la longitud del lado en el de la final, y es continua al pasar
//     de la esquina al tramo recto;
//  4. que con radios cero la regla es exactamente la de border_math::dash;
//  5. que cada pixel pintado de un grupo con lados discontinuos y radios es
//     la fraccion de las 256 muestras del nucleo que caen en el anillo, en el
//     lado que les toca y en un trazo, contada aqui con un anillo y un reparto
//     escritos aparte y
//     la posicion de rounded_dash (comparada en 7 con la escrita aqui; como
//     mucho 2 pixeles distintos por muestras a menos de una millonesima de un
//     limite), por tramos y por el oraculo, con el mismo trabajo;
//  6. el cobro de dash_arc_pixels (por esquina, la union de los pixeles de su
//     caja alargada hasta el grosor de cada lado discontinuo), contado aqui
//     pixel a pixel;
//  7. la posicion a lo largo del lado frente a la escrita aqui con la
//     integral densa, en puntos al azar del anillo: error menor que 1e-6 px;
//  8. el cobro de dash_band_pixels (noveno paso): pixeles enteros del interior
//     de banda de un lado discontinuo, fuera de las cajas de esquina y con sus
//     16 coordenadas a lo largo dentro del tramo recto, contados aqui pixel a
//     pixel, tambien bajo un recorte redondeado (solo los pixeles centrales
//     al recorte), y que border_edge_pixels cobra el resto del anillo. Que su
//     color es el de las 256 muestras lo fija ya el punto 5.
// AETHER_ROUNDED_DASH_PPM=ruta escribe la escena de muestra para mirarla.
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include "../src/rendering/software/rounded_dash.h"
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
namespace d = aether::rendering::software::rounded_dash;

namespace {
int failures = 0;
const bool verbose = std::getenv("AETHER_ROUNDED_DASH_VERBOSE") != nullptr;
void require(bool ok, const char* what, int t = -1) {
  if (!ok) { std::fprintf(stderr, "FAIL caso %d: %s\n", t, what); ++failures; }
}
constexpr double quarter = 1.5707963267948966;

// ---- Longitud de arco de referencia: Gauss-Legendre de 16 puntos en
// intervalos que se estrechan geometricamente hacia donde cambia la velocidad.
double speed(double rx, double ry, double u) { return std::hypot(rx * std::sin(u), ry * std::cos(u)); }
double dense_arc(double rx, double ry, double t) {
  static const double x[] = {-0.9894009349916499, -0.9445750230732326, -0.8656312023878318, -0.7554044083550030,
                             -0.6178762444026438, -0.4580167776572274, -0.2816035507792589, -0.0950125098376374,
                             0.0950125098376374, 0.2816035507792589, 0.4580167776572274, 0.6178762444026438,
                             0.7554044083550030, 0.8656312023878318, 0.9445750230732326, 0.9894009349916499};
  static const double w[] = {0.0271524594117541, 0.0622535239386479, 0.0951585116824928, 0.1246289712555339,
                             0.1495959888165767, 0.1691565193950025, 0.1826034150449236, 0.1894506104550685,
                             0.1894506104550685, 0.1826034150449236, 0.1691565193950025, 0.1495959888165767,
                             0.1246289712555339, 0.0951585116824928, 0.0622535239386479, 0.0271524594117541};
  std::vector<double> cuts{0, t};
  for (int i = 0; i <= 400; ++i) cuts.push_back(t * i / 400);
  const double e = std::min(rx, ry) / std::max(rx, ry);
  for (double g = e * 1e-3; g < quarter; g *= 1.3) cuts.push_back(rx >= ry ? std::min(t, g) : std::max(0.0, std::min(t, quarter - g)));
  std::sort(cuts.begin(), cuts.end());
  double total = 0;
  for (std::size_t i = 1; i < cuts.size(); ++i) {
    const double lo = cuts[i - 1], hi = cuts[i];
    if (!(hi > lo)) continue;
    const double m = (lo + hi) / 2, h = (hi - lo) / 2;
    for (int k = 0; k < 16; ++k) total += w[k] * speed(rx, ry, m + h * x[k]) * h;
  }
  return total;
}

// ---- Grupo de bordes de prueba.
struct Spec { double l, t, w, h; double th[4]; double rx[4], ry[4]; int style[4]; p::Color color[4]; };
p::BorderGroup group(const Spec& c) {
  p::BorderGroup g{};
  g.outer = {float(c.l), float(c.t), float(c.w), float(c.h)};
  g.inner = {float(c.l + c.th[3]), float(c.t + c.th[0]), float(c.w - c.th[1] - c.th[3]), float(c.h - c.th[0] - c.th[2])};
  // Orden de prep::Radii y de Spec: arriba izquierda, arriba derecha, abajo derecha, abajo izquierda.
  g.outer_radii = {float(c.rx[0]), float(c.ry[0]), float(c.rx[1]), float(c.ry[1]), float(c.rx[2]), float(c.ry[2]), float(c.rx[3]), float(c.ry[3])};
  const double ix[4] = {std::max(0.0, c.rx[0] - c.th[3]), std::max(0.0, c.rx[1] - c.th[1]), std::max(0.0, c.rx[2] - c.th[1]), std::max(0.0, c.rx[3] - c.th[3])};
  const double iy[4] = {std::max(0.0, c.ry[0] - c.th[0]), std::max(0.0, c.ry[1] - c.th[0]), std::max(0.0, c.ry[2] - c.th[2]), std::max(0.0, c.ry[3] - c.th[2])};
  g.inner_radii = {float(ix[0]), float(iy[0]), float(ix[1]), float(iy[1]), float(ix[2]), float(iy[2]), float(ix[3]), float(iy[3])};
  for (int k = 0; k < 4; ++k) g.sides[std::size_t(k)] = {c.th[k] > 0, std::uint32_t(c.style[k]), c.color[k]};
  return g;
}

// ---- Definicion escrita aparte, en coordenadas del grupo.
struct Ref {
  double l, t, r, b, th[4];
  double rx[4], ry[4], cx[4], cy[4], irx[4], iry[4], icx[4], icy[4];
  double il, it, ir, ib;
};
Ref reference_of(const p::BorderGroup& g) {
  Ref f{};
  f.l = g.outer.x; f.t = g.outer.y; f.r = double(g.outer.x) + g.outer.width; f.b = double(g.outer.y) + g.outer.height;
  f.il = g.inner.x; f.it = g.inner.y; f.ir = double(g.inner.x) + g.inner.width; f.ib = double(g.inner.y) + g.inner.height;
  f.th[0] = f.it - f.t; f.th[1] = f.r - f.ir; f.th[2] = f.b - f.ib; f.th[3] = f.il - f.l;
  const auto& o = g.outer_radii; const auto& i = g.inner_radii;
  const double orx[4] = {o.top_left_x, o.top_right_x, o.bottom_right_x, o.bottom_left_x}, ory[4] = {o.top_left_y, o.top_right_y, o.bottom_right_y, o.bottom_left_y};
  const double irx[4] = {i.top_left_x, i.top_right_x, i.bottom_right_x, i.bottom_left_x}, iry[4] = {i.top_left_y, i.top_right_y, i.bottom_right_y, i.bottom_left_y};
  for (int k = 0; k < 4; ++k) {
    const bool left = k == 0 || k == 3, top = k < 2;
    f.rx[k] = orx[k]; f.ry[k] = ory[k]; f.irx[k] = irx[k]; f.iry[k] = iry[k];
    f.cx[k] = left ? f.l + orx[k] : f.r - orx[k]; f.cy[k] = top ? f.t + ory[k] : f.b - ory[k];
    f.icx[k] = left ? f.il + irx[k] : f.ir - irx[k]; f.icy[k] = top ? f.it + iry[k] : f.ib - iry[k];
  }
  return f;
}
// Dentro de una caja con esquinas elipticas.
bool inside(double l, double t, double r, double b, const double* rx, const double* ry, const double* cx, const double* cy, double x, double y) {
  if (x < l || x > r || y < t || y > b) return false;
  for (int k = 0; k < 4; ++k) {
    if (!(rx[k] > 0 && ry[k] > 0)) continue;
    const bool left = k == 0 || k == 3, top = k < 2;
    const bool in_box = (left ? x < cx[k] : x > cx[k]) && (top ? y < cy[k] : y > cy[k]);
    if (!in_box) continue;
    const double u = (x - cx[k]) / rx[k], v = (y - cy[k]) / ry[k];
    if (u * u + v * v > 1) return false;
  }
  return true;
}
// Lado de una muestra del anillo: con la recta del vertice exterior al
// interior de cada esquina, en el orden fijo arriba, derecha, abajo, izquierda.
double cross(double ax, double ay, double bx, double by, double x, double y) { return (bx - ax) * (y - ay) - (by - ay) * (x - ax); }
int side_of(const Ref& f, double x, double y) {
  const double ox[4] = {f.l, f.r, f.r, f.l}, oy[4] = {f.t, f.t, f.b, f.b};
  const double ix[4] = {f.il, f.ir, f.ir, f.il}, iy[4] = {f.it, f.it, f.ib, f.ib};
  for (int s = 0; s < 4; ++s) {
    if (!(f.th[s] > 0)) continue;
    const int a = s, b = (s + 1) % 4;
    // Cuadrilatero ox[a],ox[b],ix[b],ix[a]; dentro si a la izquierda de todas sus aristas.
    const double qx[4] = {ox[a], ox[b], ix[b], ix[a]}, qy[4] = {oy[a], oy[b], iy[b], iy[a]};
    bool in = true;
    for (int e = 0; e < 4 && in; ++e) if (cross(qx[e], qy[e], qx[(e + 1) % 4], qy[(e + 1) % 4], x, y) < 0) in = false;
    if (in) return s;
  }
  // Dentro de la caja interior (en una esquina del hueco redondeado): el lado
  // horizontal o el vertical de la esquina segun el lado de la recta del
  // vertice exterior al interior en que cae; en la recta, el horizontal salvo
  // abajo a la derecha (orden fijo de reparto del nucleo).
  const int k = (x < (f.il + f.ir) / 2) ? (y < (f.it + f.ib) / 2 ? 0 : 3) : (y < (f.it + f.ib) / 2 ? 1 : 2);
  const int horizontal = k < 2 ? 0 : 2, vertical = (k == 0 || k == 3) ? 3 : 1;
  const bool hh = f.th[horizontal] > 0, hv = f.th[vertical] > 0;
  if (!hh && !hv) return -1;
  if (!hv) return horizontal;
  if (!hh) return vertical;
  const double c = cross(ox[k], oy[k], ix[k], iy[k], x, y);
  // Signo del lado horizontal: el de un punto del borde horizontal exterior.
  const double hx = (k == 0 || k == 3) ? ox[k] + 1 : ox[k] - 1;
  const double side_h = cross(ox[k], oy[k], ix[k], iy[k], hx, oy[k]);
  if (c == 0) return k == 2 ? vertical : horizontal;
  return (c > 0) == (side_h > 0) ? horizontal : vertical;
}
// Posicion a lo largo del lado con la longitud de arco densa.
struct RefSide { double length, start_part, straight_start, straight_end, end_part, period; };
double split_angle(double rx, double ry, double tv, double th) {
  // Recta del vertice exterior hacia el interior, en coordenadas normalizadas;
  // biseccion sobre la distancia al origen a lo largo de la recta.
  const double dx = -tv / rx, dy = -th / ry;
  if (dx == 0 && dy == 0) return 0;
  double lo = 0, hi = 1e9;
  auto norm = [&](double s) { return std::hypot(1 + s * dx, 1 + s * dy); };
  // Primer s con norma <= 1: la norma baja y luego sube, asi que se busca el
  // minimo y se biseca antes de el.
  double smin = -(dx + dy) / (dx * dx + dy * dy);
  hi = smin;
  for (int i = 0; i < 200; ++i) { const double m = (lo + hi) / 2; (norm(m) > 1 ? lo : hi) = m; }
  const double s = (lo + hi) / 2;
  return std::clamp(std::atan2(1 + s * dy, 1 + s * dx), 0.0, quarter);
}
struct RefGeo { RefSide side[4]; double split[4], at_split[4], quarter_len[4]; bool round[4]; };
RefGeo ref_geo(const Ref& f) {
  RefGeo g{};
  for (int k = 0; k < 4; ++k) {
    g.round[k] = f.rx[k] > 0 && f.ry[k] > 0;
    if (!g.round[k]) continue;
    const double tv = (k == 0 || k == 3) ? f.th[3] : f.th[1], th = k < 2 ? f.th[0] : f.th[2];
    g.split[k] = split_angle(f.rx[k], f.ry[k], std::max(0.0, tv), std::max(0.0, th));
    g.at_split[k] = dense_arc(f.rx[k], f.ry[k], g.split[k]);
    g.quarter_len[k] = dense_arc(f.rx[k], f.ry[k], quarter);
  }
  const int start[] = {0, 1, 3, 0}, finish[] = {1, 2, 2, 3};
  for (int s = 0; s < 4; ++s) {
    const bool h = s % 2 == 0; const int a = start[s], z = finish[s];
    auto& r = g.side[s];
    r.start_part = !g.round[a] ? 0 : h ? g.quarter_len[a] - g.at_split[a] : g.at_split[a];
    r.end_part = !g.round[z] ? 0 : h ? g.quarter_len[z] - g.at_split[z] : g.at_split[z];
    r.straight_start = h ? f.l + (g.round[a] ? f.rx[a] : 0) : f.t + (g.round[a] ? f.ry[a] : 0);
    r.straight_end = h ? f.r - (g.round[z] ? f.rx[z] : 0) : f.b - (g.round[z] ? f.ry[z] : 0);
    r.length = r.start_part + (r.straight_end - r.straight_start) + r.end_part;
    const double n = f.th[s] > 0 ? std::max(1.0, std::floor(r.length / (6 * f.th[s]) + .5)) : 1;
    r.period = r.length / n;
  }
  return g;
}
double ref_angle(const Ref& f, int k, double x, double y) {
  const double sx = (k == 0 || k == 3) ? -1 : 1, sy = k < 2 ? -1 : 1;
  const double qx = sx * (x - f.cx[k]) / f.rx[k], qy = sy * (y - f.cy[k]) / f.ry[k];
  return std::atan2(std::max(qy, 0.0), std::max(qx, 0.0));
}
double ref_position(const Ref& f, const RefGeo& g, int s, double x, double y) {
  const int start[] = {0, 1, 3, 0}, finish[] = {1, 2, 2, 3};
  const bool h = s % 2 == 0; const auto& r = g.side[s];
  const double coord = h ? x : y; const int a = start[s], z = finish[s];
  if (g.round[a] && coord < r.straight_start) {
    const double l = dense_arc(f.rx[a], f.ry[a], ref_angle(f, a, x, y));
    return h ? l - g.at_split[a] : g.at_split[a] - l;
  }
  if (g.round[z] && coord > r.straight_end) {
    const double l = dense_arc(f.rx[z], f.ry[z], ref_angle(f, z, x, y));
    return r.start_part + (r.straight_end - r.straight_start) + (r.end_part - (h ? l - g.at_split[z] : g.at_split[z] - l));
  }
  return r.start_part + (coord - r.straight_start);
}
// Distancia de la fase al limite mas cercano de trazo, en unidades de arco.
double dash_margin(double u, double period) {
  const double ph = u / period, f = std::abs(ph - std::floor(ph + .5));
  return std::abs(f - .25) * period;
}

constexpr int W = 180, H = 140;
struct Out { std::vector<std::uint8_t> pixels; std::uint64_t work{}, arc{}, cut{}, band{}, ring{}, edge{}; s::Status status{}; resolved::Refusal refused{}; };
Out paint(std::vector<p::Command> commands, bool reference) {
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  auto prepared = p::prepare(p::Snapshot{std::move(commands)});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { std::fprintf(stderr, "FAIL prepare\n"); std::exit(1); }
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  Out out; out.status = r.status; out.refused = r.refused; out.work = r.pixel_budget; out.arc = r.cost[s::CostKind::dash_arc_pixels]; out.cut = r.cost[s::CostKind::dash_cut_pixels]; out.band = r.cost[s::CostKind::dash_band_pixels]; out.ring = r.cost[s::CostKind::border_pixels]; out.edge = r.cost[s::CostKind::border_edge_pixels];
  if (r.status != s::Status::ok) return out;
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
  out.pixels.assign(view.begin(), view.end());
  return out;
}
std::uint64_t pixel_count(double l, double t, double r, double b) {
  l = std::max(l, 0.0); t = std::max(t, 0.0); r = std::min(r, double(W)); b = std::min(b, double(H));
  if (r <= l || b <= t) return 0;
  return std::uint64_t(std::ceil(r) - std::floor(l)) * std::uint64_t(std::ceil(b) - std::floor(t));
}

Spec random_spec(std::mt19937& rng, int t) {
  std::uniform_real_distribution<double> U(0, 1);
  auto q = [](double v) { return std::round(v * 4) / 4; };
  Spec c{};
  c.l = q(4 + U(rng) * 20); c.t = q(4 + U(rng) * 16);
  c.w = q(60 + U(rng) * (W - 30 - c.l - 60)); c.h = q(50 + U(rng) * (H - 20 - c.t - 50));
  for (int s = 0; s < 4; ++s) {
    const double r = U(rng);
    c.th[s] = r < .1 ? 0 : q(.5 + U(rng) * (r < .8 ? 6 : 14));
    c.style[s] = (U(rng) < .7 || t % 5 == 0) ? AETHER_BORDER_STYLE_DASHED : AETHER_BORDER_STYLE_SOLID;
    c.color[s] = {float(U(rng)), float(U(rng)), float(U(rng)), 1};
  }
  if (c.th[0] == 0 && c.th[1] == 0 && c.th[2] == 0 && c.th[3] == 0) c.th[0] = 3;
  // Radios por esquina: circulares, elipticos, alargados o nulos.
  for (int k = 0; k < 4; ++k) {
    const double r = U(rng);
    if (r < .12) { c.rx[k] = c.ry[k] = 0; continue; }
    const double base = 2 + U(rng) * 26;
    c.rx[k] = q(base); c.ry[k] = q(r < .5 ? base : r < .8 ? base * (.3 + U(rng) * 1.5) : base * (.05 + U(rng) * .15));
    if (U(rng) < .2) std::swap(c.rx[k], c.ry[k]);
  }
  // Que quepan: cada lado de la caja tiene que alojar sus dos radios.
  const double fx = std::min({1.0, c.w / (c.rx[0] + c.rx[1] + 1e-9), c.w / (c.rx[3] + c.rx[2] + 1e-9)});
  const double fy = std::min({1.0, c.h / (c.ry[0] + c.ry[3] + 1e-9), c.h / (c.ry[1] + c.ry[2] + 1e-9)});
  for (int k = 0; k < 4; ++k) { c.rx[k] = std::floor(c.rx[k] * fx * 4) / 4; c.ry[k] = std::floor(c.ry[k] * fy * 4) / 4; }
  return c;
}

void write_ppm(const char* path, const std::vector<std::uint8_t>& px) {
  FILE* f = std::fopen(path, "wb"); if (!f) return;
  std::fprintf(f, "P6\n%d %d\n255\n", W, H);
  for (int i = 0; i < W * H; ++i) { const std::uint8_t a = px[std::size_t(i) * 4 + 3];
    const std::uint8_t rgb[3] = {std::uint8_t(px[std::size_t(i) * 4 + 2] + (255 - a)), std::uint8_t(px[std::size_t(i) * 4 + 1] + (255 - a)), std::uint8_t(px[std::size_t(i) * 4 + 0] + (255 - a))};
    std::fwrite(rgb, 1, 3, f); }
  std::fclose(f);
}
}  // namespace

int main() {
  // 1. Longitud de arco.
  {
    double worst = 0;
    const double cases[][2] = {{10, 10}, {100, 50}, {50, 100}, {1000, 10}, {8000, 10}, {8000, 1}, {10, 8000},
                               {8000, .08}, {.08, 8000}, {3, 2000}, {8192, 8192}, {2.5, 2.25}, {.5, 30}, {300, 299}};
    for (const auto& e : cases) {
      const auto c = d::corner(e[0], e[1], 0, 0, -1, -1, 1, 1);
      for (int i = 0; i <= 2000; ++i) {
        const double t = quarter * i / 2000;
        worst = std::max(worst, std::abs(d::arc(c, t) - dense_arc(e[0], e[1], t)));
      }
      for (int i = 0; i <= d::nodes; ++i) worst = std::max(worst, std::abs(c.length[std::size_t(i)] - dense_arc(e[0], e[1], c.theta[std::size_t(i)])));
    }
    require(worst < 1e-6, "longitud de arco a menos de 1e-6 px de la integral densa");
    std::printf("arco: error maximo %.3g px\n", worst);
  }
  // 2. Corte sobre la recta de reparto.
  {
    std::mt19937 rng(7); std::uniform_real_distribution<double> U(0, 1);
    double worst = 0;
    for (int i = 0; i < 2000; ++i) {
      const double rx = .25 + U(rng) * 60, ry = .25 + U(rng) * 60;
      const double tv = U(rng) < .1 ? 0 : U(rng) * 20, th = (tv == 0 || U(rng) < .9) ? .1 + U(rng) * 20 : 0;
      const auto c = d::corner(rx, ry, rx, ry, -1, -1, tv, th);  // esquina arriba izquierda con vertice en (0, 0)
      const double px = rx - rx * std::cos(c.split), py = ry - ry * std::sin(c.split);
      // Recta de (0, 0) a (tv, th): distancia del punto, relativa.
      const double dist = std::abs(th * px - tv * py) / std::max(1e-12, std::hypot(tv, th));
      worst = std::max(worst, dist / std::max(rx, ry));
    }
    require(worst < 1e-9, "el corte esta sobre la recta del vertice exterior al interior");
  }
  // 3 y 4. Posicion en los extremos, continuidad y radios cero.
  {
    std::mt19937 rng(11);
    for (int t = 0; t < 400; ++t) {
      auto c = random_spec(rng, t);
      if (t % 4 == 0) for (int k = 0; k < 4; ++k) c.rx[k] = c.ry[k] = 0;
      const auto g = group(c);
      const auto geo = d::make(g);
      const auto f = reference_of(g);
      const bool square = c.rx[0] == 0 && c.rx[1] == 0 && c.rx[2] == 0 && c.rx[3] == 0 && c.ry[0] == 0 && c.ry[1] == 0 && c.ry[2] == 0 && c.ry[3] == 0;
      std::uniform_real_distribution<double> X(f.l, f.r), Y(f.t, f.b);
      for (int s = 0; s < 4; ++s) {
        if (!(f.th[s] > 0)) continue;
        const auto& side = geo.sides[std::size_t(s)];
        if (square) {
          for (int i = 0; i < 200; ++i) {
            const double x = X(rng), y = Y(rng);
            require(d::dash(geo, s, x, y) == s::border_math::dash(g, s, x, y), "radios cero: misma regla que border_math::dash", t);
            require(d::position(geo, s, x, y) == (s % 2 == 0 ? x - double(g.outer.x) : y - double(g.outer.y)), "radios cero: misma posicion", t);
          }
          continue;
        }
        const int start[] = {0, 1, 3, 0}, finish[] = {1, 2, 2, 3};
        const int a = start[s], z = finish[s];
        // Punto del contorno exterior en el angulo parametrico de una esquina.
        auto at = [&](int k, double th) {
          const double sx = (k == 0 || k == 3) ? -1 : 1, sy = k < 2 ? -1 : 1;
          return std::pair<double, double>{f.cx[k] + sx * f.rx[k] * std::cos(th), f.cy[k] + sy * f.ry[k] * std::sin(th)};
        };
        if (geo.corners[std::size_t(a)].round) {
          const auto [x, y] = at(a, geo.corners[std::size_t(a)].split);
          require(std::abs(d::position(geo, s, x, y)) < 1e-6, "posicion 0 en el corte de la esquina inicial", t);
        }
        if (geo.corners[std::size_t(z)].round) {
          const auto [x, y] = at(z, geo.corners[std::size_t(z)].split);
          require(std::abs(d::position(geo, s, x, y) - side.length) < 1e-6, "longitud del lado en el corte de la esquina final", t);
        }
        // Continuidad en el paso al tramo recto, sobre el contorno exterior.
        const double edge = s == 0 ? f.t : s == 1 ? f.r : s == 2 ? f.b : f.l;
        for (const double coord : {side.straight_start, side.straight_end}) {
          const double e = 1e-9;
          const double x0 = s % 2 == 0 ? coord - e : edge, y0 = s % 2 == 0 ? edge : coord - e;
          const double x1 = s % 2 == 0 ? coord + e : edge, y1 = s % 2 == 0 ? edge : coord + e;
          require(std::abs(d::position(geo, s, x0, y0) - d::position(geo, s, x1, y1)) < 1e-6, "posicion continua al pasar de esquina a tramo recto", t);
        }
      }
    }
  }
  // 5 y 6. Pixeles pintados frente a la definicion escrita aqui.
  int painted = 0, worst_mismatch = 0;
  std::uint64_t total_needed = 0, total_charged = 0;
  {
    std::mt19937 rng(2024);
    for (int t = 0; t < 120; ++t) {
      const auto c = random_spec(rng, t);
      const auto g = group(c);
      const auto oracle = paint({g}, true), spans = paint({g}, false);
      if (oracle.status != s::Status::ok) {
        if (verbose) std::fprintf(stderr, "caso %d rechazado: %s\n", t, resolved::refusal_name(oracle.refused));
        require(false, "un grupo con radios que caben y lados discontinuos se pinta", t);
        continue;
      }
      ++painted;
      require(oracle.pixels == spans.pixels, "tramos = oraculo", t);
      require(oracle.work == spans.work, "mismo trabajo por tramos y por oraculo", t);
      const auto f = reference_of(g);
      const auto rg = ref_geo(f);
      const auto geo = d::make(g);
      // Pixeles con alguna muestra que evalua el arco de la esquina k (bit k),
      // segun la definicion escrita aqui; el cobro del nucleo los tiene que cubrir.
      std::vector<unsigned char> evaluated(std::size_t(W) * H, 0);
      bool any_dashed = false;
      for (int s = 0; s < 4; ++s) if (f.th[s] > 0 && c.style[s] == AETHER_BORDER_STYLE_DASHED) any_dashed = true;
      int mismatched = 0;
      for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        // El nucleo muestrea el pixel recortado a la caja exterior y escala por su area.
        const double bl = std::max(double(x), f.l), bt = std::max(double(y), f.t), br = std::min(x + 1.0, f.r), bb = std::min(y + 1.0, f.b);
        double sums[4] = {}; bool near = false;
        if (br > bl && bb > bt)
        for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx) {
          const double px = bl + (sx + .5) * (br - bl) / 16, py = bt + (sy + .5) * (bb - bt) / 16;
          if (!inside(f.l, f.t, f.r, f.b, f.rx, f.ry, f.cx, f.cy, px, py)) continue;
          if (inside(f.il, f.it, f.ir, f.ib, f.irx, f.iry, f.icx, f.icy, px, py)) continue;
          const int s = side_of(f, px, py);
          if (s < 0 || !(f.th[s] > 0)) continue;
          if (c.style[s] == AETHER_BORDER_STYLE_DASHED) {
            // Esquina cuyo arco evalua la muestra: fuera del tramo recto del lado.
            {
              const int first[] = {0, 1, 3, 0}, last[] = {1, 2, 2, 3};
              const int ka = first[s], kz = last[s];
              const double coord = s % 2 == 0 ? px : py;
              const double lo = s % 2 == 0 ? f.l + (rg.round[ka] ? f.rx[ka] : 0) : f.t + (rg.round[ka] ? f.ry[ka] : 0);
              const double hi = s % 2 == 0 ? f.r - (rg.round[kz] ? f.rx[kz] : 0) : f.b - (rg.round[kz] ? f.ry[kz] : 0);
              if (rg.round[ka] && coord < lo) evaluated[std::size_t(y) * W + x] |= (unsigned char)(1u << ka);
              else if (rg.round[kz] && coord > hi) evaluated[std::size_t(y) * W + x] |= (unsigned char)(1u << kz);
            }
            // La posicion del nucleo: la seccion 7 la compara con la escrita aqui.
            const double u = d::position(geo, s, px, py);
            if (dash_margin(u, rg.side[s].period) < 1e-6) near = true;
            const double ph = u / rg.side[s].period;
            if (!(std::abs(ph - std::floor(ph + .5)) < .25)) continue;
          }
          const auto& col = c.color[s];
          sums[0] += col.b; sums[1] += col.g; sums[2] += col.r; sums[3] += 1;
        }
        const std::uint8_t* got = &oracle.pixels[(std::size_t(y) * W + std::size_t(x)) * 4];
        const double scale = (br > bl && bb > bt) ? (br - bl) * (bb - bt) / 256 : 0;
        bool same = got[3] == s::render_kernel::byte(std::clamp(sums[3] * scale, 0.0, 1.0));
        for (int k = 0; k < 3 && same; ++k) same = got[k] == std::min(unsigned(got[3]), unsigned(s::render_kernel::byte(std::clamp(sums[k] * scale, 0.0, 1.0))));
        if (!same && verbose && std::getenv("AETHER_ROUNDED_DASH_SAMPLES")) {
          namespace k = s::render_kernel;
          const k::Rect o{f.l, f.t, f.r, f.b}, in{f.il, f.it, f.ir, f.ib};
          const auto oc = k::corners_of(g.outer_radii), ic = k::corners_of(g.inner_radii);
          for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx) {
            const double px = bl + (sx + .5) * (br - bl) / 16, py = bt + (sy + .5) * (bb - bt) / 16;
            const bool mine_in = inside(f.l, f.t, f.r, f.b, f.rx, f.ry, f.cx, f.cy, px, py) && !inside(f.il, f.it, f.ir, f.ib, f.irx, f.iry, f.icx, f.icy, px, py);
            const bool k_in = k::corner_inside(o, oc, px, py) && !(k::contains(in, 0, px, py) && k::corner_inside(in, ic, px, py));
            const int ms = mine_in ? side_of(f, px, py) : -9, ks = k_in ? k::rounded_border_owner(g, ic, px, py) : -9;
            if (mine_in != k_in || ms != ks) std::fprintf(stderr, "  muestra (%.5f,%.5f): aqui %d/%d nucleo %d/%d\n", px, py, mine_in, ms, k_in, ks);
          }
        }
        if (!same) {
          ++mismatched;
          if (verbose) std::fprintf(stderr, "caso %d (%d,%d): nucleo %u, aqui %g%s\n", t, x, y, got[3], sums[3], near ? " (muestra junto a un limite)" : "");
        }
      }
      worst_mismatch = std::max(worst_mismatch, mismatched);
      // 6. Cobro: cada pixel que evalua el arco de k esta cobrado por k, y el
      // nucleo cobra justo la suma de ArcCharge sobre el objetivo.
      {
        const auto ac = d::arc_charge(g, {f.l, f.t, f.r, f.b}, {f.il, f.it, f.ir, f.ib});
        std::uint64_t charged = 0, needed = 0;
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
          charged += std::uint64_t(ac.hits(x, y));
          const unsigned e = evaluated[std::size_t(y) * W + x];
          for (int k = 0; k < 4; ++k) if (e >> k & 1) {
            ++needed;
            require(ac.hits(x, y, 1u << k) == 1, "el cobro cubre cada pixel que evalua el arco", t);
          }
        }
        // Decimotercer paso: cada pixel de esquina va a dash_cut_pixels, y a
        // dash_arc_pixels solo si alguna muestra puede ir a la regla exacta.
        if (any_dashed) require(oracle.cut == charged && oracle.arc <= charged,
                                "cobro de dash_arc_pixels y dash_cut_pixels = suma de ArcCharge", t);
        else require(oracle.arc == 0 && oracle.cut == 0 && charged == 0, "sin lados discontinuos no se cobra arco", t);
        total_needed += needed; total_charged += charged;
      }
      require(mismatched <= 2, "cobertura igual a las muestras del nucleo", t);
      if (t == 0) if (const char* path = std::getenv("AETHER_ROUNDED_DASH_PPM")) write_ppm(path, oracle.pixels);
    }
  }
  // Tarjeta tipica para mirarla: radio 16, 3 px discontinuo; y una elipse ancha.
  if (const char* path = std::getenv("AETHER_ROUNDED_DASH_CARD_PPM")) {
    Spec c{}; c.l = 10; c.t = 10; c.w = 90; c.h = 60;
    Spec e{}; e.l = 110; e.t = 20; e.w = 60; e.h = 100;
    for (int k = 0; k < 4; ++k) {
      c.th[k] = 3; c.rx[k] = c.ry[k] = 16; c.style[k] = AETHER_BORDER_STYLE_DASHED; c.color[k] = {.2f, .3f, .8f, 1};
      e.th[k] = k % 2 ? 2 : 4; e.rx[k] = 30; e.ry[k] = 50; e.style[k] = AETHER_BORDER_STYLE_DASHED; e.color[k] = {.8f, .2f, .2f, 1};
    }
    const auto out = paint({group(c), group(e)}, false);
    if (out.status == s::Status::ok) write_ppm(path, out.pixels);
    else std::fprintf(stderr, "tarjeta: estado %d motivo %s\n", int(out.status), resolved::refusal_name(out.refused));
  }
  // 7. Posicion del nucleo frente a la escrita aqui, en puntos al azar del anillo.
  {
    std::mt19937 rng(99);
    double worst = 0;
    for (int t = 0; t < 120; ++t) {
      const auto c = random_spec(rng, t);
      const auto g = group(c);
      const auto geo = d::make(g);
      const auto f = reference_of(g);
      const auto rg = ref_geo(f);
      std::uniform_real_distribution<double> X(f.l, f.r), Y(f.t, f.b);
      for (int i = 0; i < 400; ++i) {
        const double x = X(rng), y = Y(rng);
        if (!inside(f.l, f.t, f.r, f.b, f.rx, f.ry, f.cx, f.cy, x, y) || inside(f.il, f.it, f.ir, f.ib, f.irx, f.iry, f.icx, f.icy, x, y)) continue;
        const int s = side_of(f, x, y);
        if (s < 0) continue;
        worst = std::max(worst, std::abs(d::position(geo, s, x, y) - ref_position(f, rg, s, x, y)));
        require(std::abs(geo.sides[std::size_t(s)].period - rg.side[s].period) < 1e-6, "mismo periodo", t);
      }
    }
    require(worst < 1e-6, "posicion a lo largo del lado a menos de 1e-6 px de la escrita aqui");
    std::printf("posicion: error maximo %.3g px\n", worst);
  }
  // 8. Cobro de dash_band_pixels, contado aqui pixel a pixel.
  std::uint64_t band_total = 0, clipped_total = 0; int band_cases = 0;
  {
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> U(0, 1);
    const int start[] = {0, 1, 3, 0}, finish[] = {1, 2, 2, 3};
    // Pixel [x, x+1] x [y, y+1] que solapa alguna caja de esquina (rx por ry) de la caja dada.
    const auto in_corner = [](double l, double t, double r, double b, const double* rx, const double* ry, int x, int y) {
      const double bl[] = {l, r - rx[1], r - rx[2], l}, bt[] = {t, t, b - ry[2], b - ry[3]};
      for (int k = 0; k < 4; ++k)
        if (rx[k] > 0 && ry[k] > 0 && x < bl[k] + rx[k] && x + 1.0 > bl[k] && y < bt[k] + ry[k] && y + 1.0 > bt[k]) return true;
      return false;
    };
    for (int t = 0; t < 120; ++t) {
      const auto c = random_spec(rng, t);
      const auto g = group(c);
      const auto f = reference_of(g);
      // Recorte redondeado con radios distintos por esquina, dentro del grupo.
      const double cl = std::round((f.l + U(rng) * 12) * 4) / 4, ct = std::round((f.t + U(rng) * 12) * 4) / 4;
      const double cr = std::round((f.r - U(rng) * 12) * 4) / 4, cb = std::round((f.b - U(rng) * 12) * 4) / 4;
      double crx[4], cry[4];
      for (int k = 0; k < 4; ++k) { crx[k] = std::round(U(rng) * 40) / 2; cry[k] = std::round(U(rng) * 40) / 2; }
      crx[0] = std::max(crx[0], 3.0); cry[0] = std::max(cry[0], 5.0);
      p::Radii q{float(crx[0]), float(cry[0]), float(crx[1]), float(cry[1]), float(crx[2]), float(cry[2]), float(crx[3]), float(cry[3])};
      for (int clip = 0; clip < 2; ++clip) {
        std::vector<p::Command> commands;
        if (clip) commands.push_back(p::PushClip{{float(cl), float(ct), float(cr - cl), float(cb - ct)}, q});
        commands.push_back(g);
        if (clip) commands.push_back(p::PopClip{});
        const auto spans = paint(commands, false), oracle = paint(commands, true);
        if (spans.status != s::Status::ok || oracle.status != s::Status::ok) continue;
        std::uint64_t expected = 0;
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
          const double l = x, r = x + 1.0, tp = y, b = y + 1.0;
          if (!(l >= f.l && r <= f.r && tp >= f.t && b <= f.b)) continue;
          if (in_corner(f.l, f.t, f.r, f.b, f.rx, f.ry, x, y)) continue;
          if (clip && (!(l >= cl && r <= cr && tp >= ct && b <= cb) || in_corner(cl, ct, cr, cb, crx, cry, x, y))) continue;
          int side = -1;
          if (l >= f.il && r <= f.ir) { if (tp >= f.t && b <= f.it) side = 0; else if (tp >= f.ib && b <= f.b) side = 2; }
          if (side < 0 && tp >= f.it && b <= f.ib) { if (l >= f.l && r <= f.il) side = 3; else if (l >= f.ir && r <= f.r) side = 1; }
          if (side < 0 || c.style[side] != AETHER_BORDER_STYLE_DASHED || !(f.th[side] > 0)) continue;
          const bool h = side % 2 == 0; const int a = start[side], z = finish[side];
          const double first = (h ? l : tp) + .5 / 16, last = (h ? l : tp) + 15.5 / 16;
          const double lo = h ? f.l + f.rx[a] : f.t + f.ry[a], hi = h ? f.r - f.rx[z] : f.b - f.ry[z];
          if (f.rx[a] > 0 && f.ry[a] > 0 && first < lo) continue;
          if (f.rx[z] > 0 && f.ry[z] > 0 && last > hi) continue;
          ++expected;
        }
        require(spans.band == expected, clip ? "dash_band_pixels bajo recorte = recuento escrito aqui" : "dash_band_pixels por tramos = recuento escrito aqui", t);
        require(oracle.band == expected, "dash_band_pixels del oraculo = recuento escrito aqui", t);
        require(spans.pixels == oracle.pixels && spans.work == oracle.work, "mismos bytes y trabajo por tramos y por oraculo", t);
        if (!clip) {
          // El resto del anillo, salvo el hueco y la banda de lados solidos, se cobra muestreado.
          namespace k = aether::rendering::software::render_kernel;
          const k::Rect o{f.l, f.t, f.r, f.b}, in{f.il, f.it, f.ir, f.ib};
          const auto r = k::intersect({0, 0, double(W), double(H)}, o);
          const bool curved = true;
          const auto quick = k::quick_border_pixels(g, o, in, r, curved);
          require(spans.edge == spans.ring - quick - expected, "border_edge_pixels = anillo - atajos - banda discontinua", t);
          band_total += expected; ++band_cases;
        } else clipped_total += expected;
      }
    }
    require(band_cases >= 100 && band_total > 0 && clipped_total > 0, "el atajo de banda se ejerce, tambien bajo recorte");
  }
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::printf("discontinuo con radios: %d grupos pintados, como mucho %d pixeles distintos por caso; cobro de arco %llu pixeles para %llu que lo evaluan; %llu pixeles de banda discontinua en %d grupos sin muestrear (%llu bajo recorte)\n", painted, worst_mismatch, (unsigned long long)total_charged, (unsigned long long)total_needed, (unsigned long long)band_total, band_cases, (unsigned long long)clipped_total);
  return 0;
}
