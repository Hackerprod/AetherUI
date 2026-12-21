// Render propio, T4.2, vigesimo primer paso: rounded_area, corners_area y
// joint_area cuentan sus 256 muestras con lo que solo depende de la subcolumna
// o de la subfila calculado una vez (CircleGrid, CornerGrid, ClipGrid), con las
// mismas operaciones que contains(), corner_inside() y clip_contains(). Esta
// prueba fija:
//  1. que CircleGrid, CornerGrid y ClipGrid dan, muestra a muestra, lo mismo
//     que contains(), corner_inside() y clip_contains() en figuras al azar
//     (radio uniforme, radios que no caben, radio cero, esquinas elipticas y
//     circulares, cadenas de 1 a 4 niveles de recorte) y cajas al azar cerca de
//     las esquinas, enteras, fraccionarias y diminutas;
//  2. que rounded_area, corners_area y joint_area (con figura, hueco y
//     recorte, tambien con 5 niveles, donde ClipGrid cede a clip_contains) dan
//     el mismo double con la rejilla y sin ella (grid_coverage_off), y que la
//     rejilla cuenta bastantes pixeles;
//  3. que en puntos casi sobre el borde (a unos ulp de la circunferencia o de
//     la elipse, y empates exactos con ternas pitagoricas) y en rectangulos de
//     ancho cero con una muestra justo en su borde, las rejillas y las tres
//     funciones siguen dando lo mismo, porque ahi el orden de las operaciones
//     decide;
//  4. que en escenas al azar (rellenos con radios uniformes y elipticos bajo 0 a
//     3 recortes redondeados anidados, posiciones fraccionarias) el cuadro sale
//     con los mismos bytes con la rejilla y sin ella, por tramos y por oraculo.
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace s = aether::rendering::software;
namespace k = aether::rendering::software::render_kernel;

namespace {
int failures = 0;
void require(bool ok, const char* what, int t = -1) {
  if (!ok) { std::fprintf(stderr, "FAIL caso %d: %s\n", t, what); ++failures; }
}
constexpr int W = 256, H = 192;
std::mt19937 rng(20261219);
double U() { return std::uniform_real_distribution<double>(0, 1)(rng); }
double q4(double v) { return std::round(v * 4) / 4; }

k::Rect random_rect() {
  const double w = U() < .1 ? 0 : q4(4 + U() * 120), h = U() < .1 ? 0 : q4(4 + U() * 90);
  const double l = U() < .5 ? q4(U() * 60) : U() * 60, t = U() < .5 ? q4(U() * 60) : U() * 60;
  return {l, t, l + w, t + h};
}
k::Corners random_corners(const k::Rect& o, bool fit) {
  k::Corners c;
  const double w = o.r - o.l, h = o.b - o.t;
  const bool round = U() < .3;
  for (int i = 0; i < 4; ++i) {
    c.x[i] = U() < .15 ? 0 : (fit ? U() * (round ? std::min(w, h) : w) / 2 : U() * w);
    c.y[i] = round ? c.x[i] : (U() < .15 ? 0 : (fit ? U() * h / 2 : U() * h));
    if (fit && (c.x[i] == 0 || c.y[i] == 0)) c.x[i] = c.y[i] = 0;  // como la regla de CSS
  }
  return c;
}
k::Rect box_near(const k::Rect& o) {
  const double cx = U() < .5 ? o.l : o.r, cy = U() < .5 ? o.t : o.b;
  const double x = std::floor(cx + (U() - .5) * 30) + (U() < .3 ? U() : 0);
  const double y = std::floor(cy + (U() - .5) * 30) + (U() < .3 ? U() : 0);
  const double bw = U() < .6 ? 1 : (U() < .2 ? 1e-3 : U()), bh = U() < .6 ? 1 : (U() < .2 ? 1e-3 : U());
  return {x, y, x + bw, y + bh};
}
double px_of(const k::Rect& b, int sx) { return b.l + (sx + .5) * (b.r - b.l) / 16; }
double py_of(const k::Rect& b, int sy) { return b.t + (sy + .5) * (b.b - b.t) / 16; }

// 1. Rejillas frente a las funciones de una muestra.
void grids() {
  std::uint64_t compared = 0, inside = 0, on_edge = 0, corner_edge = 0;
  for (int t = 0; t < 20000; ++t) {
    k::Rect o = random_rect();
    const k::Rect b = box_near(o);
    // Bordes de la figura justo sobre una muestra (x==o.r, y==o.t...): las
    // pruebas de limite son de igualdad estricta.
    if (U() < .3) {
      const double ex = px_of(b, int(U() * 16)), ey = py_of(b, int(U() * 16));
      if (U() < .5 && ex > o.l) o.r = ex; else if (ex < o.r) o.l = ex;
      if (U() < .5 && ey > o.t) o.b = ey; else if (ey < o.b) o.t = ey;
      ++on_edge;
    }
    const double r = U() < .1 ? 0 : (U() < .8 ? U() * std::min(o.r - o.l, o.b - o.t) / 2 : U() * 80);
    k::Corners c = random_corners(o, U() < .8);
    // Caja de una esquina justo sobre una subcolumna o subfila.
    if (U() < .3) {
      const int kk = int(U() * 4);
      const double ex = px_of(b, int(U() * 16)), ey = py_of(b, int(U() * 16));
      const double cx = kk == 0 || kk == 3 ? ex - o.l : o.r - ex, cy = kk < 2 ? ey - o.t : o.b - ey;
      if (cx >= 0 && cy >= 0) { c.x[kk] = cx; c.y[kk] = cy; ++corner_edge; }
    }
    const k::CircleGrid cg(o, r, b);
    const k::CornerGrid kg(o, c, b);
    for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx) {
      const double x = px_of(b, sx), y = py_of(b, sy);
      const bool a = k::contains(o, r, x, y), e = k::corner_inside(o, c, x, y);
      require(cg.inside(sx, sy) == a, "CircleGrid distinto de contains", t);
      require(kg.inside(sx, sy) == e, "CornerGrid distinto de corner_inside", t);
      compared += 2; inside += a + e;
      if (failures) return;
    }
  }
  // Cadenas de recorte.
  for (int t = 0; t < 6000; ++t) {
    const int depth = 1 + int(U() * 4);
    k::CurvedClip levels[4];
    for (int d = 0; d < depth; ++d) {
      k::CurvedClip& c = levels[d];
      c.original = random_rect();
      if (U() < .5) { c.elliptic = true; c.corners = random_corners(c.original, true); }
      else c.radius = U() * std::min(c.original.r - c.original.l, c.original.b - c.original.t) / 2;
      c.outer = d ? &levels[d - 1] : nullptr;
    }
    const k::CurvedClip& c = levels[depth - 1];
    const k::Rect b = box_near(levels[int(U() * depth)].original);
    const k::ClipGrid g(c, b);
    require(g.ok, "ClipGrid rechaza 4 niveles o menos", t);
    for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx) {
      const bool a = k::clip_contains(c, px_of(b, sx), py_of(b, sy));
      require(g.inside(sx, sy) == a, "ClipGrid distinto de clip_contains", t);
      ++compared; inside += a;
      if (failures) return;
    }
  }
  std::printf("rejillas: %llu muestras iguales a contains, corner_inside y clip_contains (%llu dentro); "
              "%llu figuras con un borde sobre una muestra, %llu con una caja de esquina sobre una muestra\n",
              (unsigned long long)compared, (unsigned long long)inside, (unsigned long long)on_edge, (unsigned long long)corner_edge);
  require(compared > 10000000 && inside > 2000000, "pocas muestras comparadas o dentro");
}

// 3. Casi empates y empates exactos.
void near_ties() {
  std::uint64_t compared = 0, exact = 0, empty_edge = 0, tie_pixels = 0;
  for (int t = 0; t < 200000; ++t) {
    const int x = int(U() * 40), y = int(U() * 40);
    const k::Rect b{double(x), double(y), double(x) + 1, double(y) + 1};
    const int i = int(U() * 16), j = int(U() * 16);
    const double px = px_of(b, i), py = py_of(b, j);
    const int kk = int(U() * 4);
    const double sx = kk == 0 || kk == 3 ? 1 : -1, sy = kk < 2 ? 1 : -1;  // del vertice hacia el centro
    double rx, ry, cx, cy;
    if (t % 4 == 0) {
      // Empate exacto: terna pitagorica escalada por una potencia de 2.
      const double scale = std::ldexp(1.0, int(U() * 4) - 1);
      const bool swap = U() < .5;
      const double a = (swap ? 4 : 3) * scale, bb = (swap ? 3 : 4) * scale;
      rx = ry = 5 * scale; cx = px + sx * a; cy = py + sy * bb; ++exact;
    } else {
      const double ang = (.05 + .9 * U()) * 1.5707963267948966;
      rx = .5 + U() * 30; ry = t % 4 == 1 ? rx : .5 + U() * 30;
      cx = px + sx * rx * std::cos(ang); cy = py + sy * ry * std::sin(ang);
    }
    // Figura cuya esquina kk tiene su centro en (cx,cy).
    const double w = 2 * rx + 1 + U() * 20, h = 2 * ry + 1 + U() * 20;
    const double l = kk == 0 || kk == 3 ? cx - rx : cx + rx - w, top = kk < 2 ? cy - ry : cy + ry - h;
    const k::Rect o{l, top, l + w, top + h};
    k::Corners c; for (int q = 0; q < 4; ++q) { c.x[q] = rx; c.y[q] = ry; }
    const k::CornerGrid kg(o, c, b);
    require(kg.inside(i, j) == k::corner_inside(o, c, px, py), "CornerGrid distinto cerca del borde", t);
    ++compared;
    if (rx == ry) {
      const k::CircleGrid cg(o, rx, b);
      require(cg.inside(i, j) == k::contains(o, rx, px, py), "CircleGrid distinto cerca del borde", t);
      std::uint64_t s1 = 0, s2 = 0;
      k::grid_coverage_off = false;
      const double a1 = k::rounded_area(o, o, rx, x, y, s1);
      k::grid_coverage_off = true;
      const double a2 = k::rounded_area(o, o, rx, x, y, s2);
      k::grid_coverage_off = false;
      require(std::memcmp(&a1, &a2, sizeof a1) == 0, "rounded_area cambia cerca del borde", t);
      tie_pixels += s1;
      ++compared;
    }
    {
      std::uint64_t s1 = 0, s2 = 0;
      k::grid_coverage_off = false;
      const double a1 = k::corners_area(o, o, c, x, y, s1);
      k::grid_coverage_off = true;
      const double a2 = k::corners_area(o, o, c, x, y, s2);
      k::grid_coverage_off = false;
      require(std::memcmp(&a1, &a2, sizeof a1) == 0, "corners_area cambia cerca del borde", t);
      tie_pixels += s1;
      ++compared;
    }
    // Rectangulo de ancho o alto cero con la muestra justo en su borde.
    if (t % 8 == 0) {
      const k::Rect z = U() < .5 ? k::Rect{px, py - 3, px, py + 3} : k::Rect{px - 3, py, px + 3, py};
      const double zr = U() < .5 ? 0 : 1;
      const k::CircleGrid zg(z, zr, b);
      require(zg.inside(i, j) == k::contains(z, zr, px, py), "CircleGrid distinto en un rectangulo vacio", t);
      ++empty_edge;
    }
    if (failures) return;
  }
  std::printf("casi empates: %llu comparaciones iguales (%llu empates exactos, %llu rectangulos vacios con la muestra en su borde, %llu pixeles muestreados)\n",
              (unsigned long long)compared, (unsigned long long)exact, (unsigned long long)empty_edge, (unsigned long long)tie_pixels);
  require(tie_pixels > 100000, "pocos pixeles muestreados cerca del borde");
}

using Draw = k::DrawData<text::GlyphMaskA8, p::LinearGradientFill>;
p::Radii radii_of(const k::Corners& c) {
  return {float(c.x[0]), float(c.y[0]), float(c.x[1]), float(c.y[1]), float(c.x[2]), float(c.y[2]), float(c.x[3]), float(c.y[3])};
}

// 2. Las tres funciones con la rejilla y sin ella.
void functions() {
  std::uint64_t compared = 0, deep = 0; unsigned long long by_grid = 0;
  k::grid_coverage_pixels = 0;
  for (int t = 0; t < 60000; ++t) {
    const k::Rect o = random_rect();
    const k::Rect clipped{o.l + (U() < .5 ? 0 : U() * 5), o.t + (U() < .5 ? 0 : U() * 5), o.r - (U() < .5 ? 0 : U() * 5), o.b - (U() < .5 ? 0 : U() * 5)};
    const double r = U() * std::min(o.r - o.l, o.b - o.t) / 2;
    const k::Corners c = random_corners(o, true);
    const k::Rect pix = box_near(o);
    const int x = int(std::floor(pix.l)), y = int(std::floor(pix.t));
    std::uint64_t s1 = 0, s2 = 0;
    k::grid_coverage_off = false;
    const double a1 = k::rounded_area(clipped, o, r, x, y, s1), b1 = k::corners_area(clipped, o, c, x, y, s1);
    k::grid_coverage_off = true;
    const double a2 = k::rounded_area(clipped, o, r, x, y, s2), b2 = k::corners_area(clipped, o, c, x, y, s2);
    k::grid_coverage_off = false;
    require(std::memcmp(&a1, &a2, sizeof a1) == 0, "rounded_area cambia con la rejilla", t);
    require(std::memcmp(&b1, &b2, sizeof b1) == 0, "corners_area cambia con la rejilla", t);
    require(s1 == s2, "cambia el numero de pixeles muestreados", t);
    // joint_area: figura, hueco y recorte de 1 a 5 niveles.
    Draw d{};
    d.original = o; d.elliptic = U() < .5;
    if (d.elliptic) d.corners = radii_of(c); else d.radius = r;
    const double inset = U() * 12;
    d.inner_original = {o.l + inset, o.t + inset, o.r - inset, o.b - inset};
    d.inner_elliptic = U() < .5;
    if (d.inner_elliptic) d.inner_corners = radii_of(random_corners(d.inner_original, true));
    else d.inner_radius = U() < .3 ? 0 : std::max(0.0, r - inset);
    const int depth = 1 + int(U() * 5);
    std::vector<k::CurvedClip> levels(static_cast<std::size_t>(depth));
    for (int i = 0; i < depth; ++i) {
      k::CurvedClip& cl = levels[std::size_t(i)];
      cl.original = {o.l - 10 + U() * 20, o.t - 10 + U() * 20, o.r - 10 + U() * 20, o.b - 10 + U() * 20};
      if (!(cl.original.r > cl.original.l && cl.original.b > cl.original.t)) cl.original = o;
      if (U() < .5) { cl.elliptic = true; cl.corners = random_corners(cl.original, true); }
      else cl.radius = U() * std::min(cl.original.r - cl.original.l, cl.original.b - cl.original.t) / 2;
      cl.outer = i ? &levels[std::size_t(i - 1)] : nullptr;
    }
    d.clip = levels.back();
    if (depth == 5) ++deep;
    const k::Rect b = k::intersect(clipped, {double(x), double(y), double(x) + 1, double(y) + 1});
    if (!k::empty(b)) {
      std::uint64_t j1 = 0, j2 = 0;
      const double c1 = k::joint_area(d, b, j1);
      k::grid_coverage_off = true;
      const double c2 = k::joint_area(d, b, j2);
      k::grid_coverage_off = false;
      require(std::memcmp(&c1, &c2, sizeof c1) == 0, "joint_area cambia con la rejilla", t);
      ++compared;
    }
    compared += 2;
    if (failures) return;
  }
  by_grid = k::grid_coverage_pixels;
  std::printf("funciones: %llu resultados iguales con la rejilla y sin ella (%llu con 5 niveles de recorte); %llu pixeles por rejilla\n",
              (unsigned long long)compared, (unsigned long long)deep, by_grid);
  require(by_grid > 10000, "pocos pixeles por rejilla");
  require(deep > 1000, "pocas cadenas de 5 niveles");
}

std::vector<p::Command> random_scene() {
  std::vector<p::Command> c{p::Fill{{0, 0, float(W), float(H)}, {}, {1, 1, 1, 1}}};
  const int clips = int(U() * 4);
  for (int d = 0; d < clips; ++d) {
    const double w = q4(60 + U() * 150), h = q4(50 + U() * 120), l = q4(U() * (W - w)), t = q4(U() * (H - h));
    const k::Rect o{l, t, l + w, t + h};
    k::Corners cr = random_corners(o, true);
    if (U() < .5) { const double u = U() * std::min(w, h) / 2; for (int i = 0; i < 4; ++i) cr.x[i] = cr.y[i] = u; }
    c.push_back(p::PushClip{{float(l), float(t), float(w), float(h)}, radii_of(cr)});
  }
  const int fills = 1 + int(U() * 5);
  for (int i = 0; i < fills; ++i) {
    const double w = U() < .5 ? std::round(10 + U() * 140) : 10 + U() * 140, h = U() < .5 ? std::round(8 + U() * 110) : 8 + U() * 110;
    const double l = U() < .5 ? std::round(U() * (W - w)) : U() * (W - w), t = U() < .5 ? std::round(U() * (H - h)) : U() * (H - h);
    const k::Rect o{l, t, l + w, t + h};
    k::Corners cr = random_corners(o, true);
    if (U() < .5) { const double u = U() * std::min(w, h) / 2; for (int j = 0; j < 4; ++j) cr.x[j] = cr.y[j] = u; }
    c.push_back(p::Fill{{float(l), float(t), float(w), float(h)}, radii_of(cr), {float(U()), float(U()), float(U()), U() < .7 ? 1.0f : float(.3 + U() * .7)}});
  }
  for (int d = 0; d < clips; ++d) c.push_back(p::PopClip{});
  return c;
}
struct Out { std::vector<std::uint8_t> pixels; s::Status status{}; };
Out paint(const std::vector<p::Command>& cmds, bool reference, bool grid) {
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  auto prepared = p::prepare(p::Snapshot{cmds});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { std::fprintf(stderr, "FAIL prepare\n"); std::exit(1); }
  k::grid_coverage_off = !grid;
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  k::grid_coverage_off = false;
  Out out; out.status = r.status;
  if (r.status != s::Status::ok) return out;
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
  out.pixels.assign(view.begin(), view.end());
  return out;
}

// 4. Escenas al azar.
void scenes() {
  int painted = 0, refused = 0;
  std::uint64_t compared = 0;
  k::grid_coverage_pixels = 0;
  for (int t = 0; t < 400; ++t) {
    const auto cmds = random_scene();
    const Out on = paint(cmds, false, true), on_ref = paint(cmds, true, true);
    const Out off = paint(cmds, false, false), off_ref = paint(cmds, true, false);
    require(on.status == off.status && on.status == on_ref.status && off.status == off_ref.status, "estado distinto", t);
    if (on.status != s::Status::ok) { ++refused; continue; }
    ++painted;
    require(on.pixels == off.pixels, "la rejilla cambia bytes por tramos", t);
    require(on_ref.pixels == off_ref.pixels, "la rejilla cambia bytes en el oraculo", t);
    require(on.pixels == on_ref.pixels, "tramos y oraculo distintos", t);
    compared += on.pixels.size();
  }
  std::printf("%d escenas pintadas (%d rechazadas), %llu bytes comparados; %llu pixeles por rejilla\n",
              painted, refused, (unsigned long long)compared, (unsigned long long)k::grid_coverage_pixels);
  require(painted >= 380, "pocas escenas pintadas");
  require(k::grid_coverage_pixels > 20000, "pocos pixeles por rejilla en las escenas");
}
}  // namespace

int main() {
  grids();
  near_ties();
  functions();
  scenes();
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::printf("ok\n");
  return 0;
}
