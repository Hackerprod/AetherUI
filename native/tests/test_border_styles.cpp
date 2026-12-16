// Render propio, T4.4 primer paso: estilos de borde punteado (dotted), doble
// (double), groove, ridge, inset y outset en lados rectos. Esta prueba fija:
//  1. que en 400 grupos al azar (coordenadas fraccionarias, grosores distintos
//     por lado, algunos a 0 o por debajo de los umbrales, estilos mezclados,
//     colores translucidos y lados ausentes) los tramos y el oraculo dan los
//     mismos bytes, y que esos bytes son los de una referencia escrita aparte:
//     las mismas 256 muestras por pixel, el reparto entre lados por la menor
//     profundidad relativa (profundidad dividida por el grosor del lado, que es
//     la diagonal de la esquina exterior a la interior) y cada estilo descrito
//     como figuras: franjas por su profundidad, puntos como circulos;
//  2. lo que se ve en bordes gruesos: el tercio central de un doble vacio, las
//     mitades de groove y ridge con su tono, inset y outset oscuros o claros por
//     lado, los puntos del punteado contados, centrados y separados, y los
//     umbrales (doble de menos de 3 px y groove de menos de 2 px pintan como
//     solido, byte a byte);
//  3. que con radios se rechazan con motivo y que bajo un recorte redondeado
//     se pintan igual por tramos que por oraculo.
//  4. (segundo paso) el cobro: dash_band_pixels cuenta exactamente los pixeles
//     enteros del interior de banda de un lado doble, groove, ridge, inset u
//     outset (ademas de los discontinuos, que aqui no hay), y
//     border_edge_pixels el resto del anillo que no es hueco ni banda de un lado
//     solido o ausente; contado aqui pixel a pixel, por tramos y por oraculo.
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
void require(bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; } }
constexpr int W = 200, H = 150;

s::Result render(std::vector<p::Command> commands, bool reference, std::vector<std::uint8_t>* out) {
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  auto prepared = p::prepare(p::Snapshot{std::move(commands)});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { std::fprintf(stderr, "FAIL prepare\n"); std::exit(1); }
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  if (r.status == s::Status::ok && out) {
    std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
    if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
    out->assign(view.begin(), view.end());
  }
  return r;
}
std::vector<std::uint8_t> paint(const std::vector<p::Command>& commands, bool reference) {
  std::vector<std::uint8_t> out;
  const auto r = render(commands, reference, &out);
  if (r.status != s::Status::ok) { std::fprintf(stderr, "FAIL render estado %d motivo %s\n", int(r.status), resolved::refusal_name(r.refused)); std::exit(1); }
  return out;
}

// ---- Referencia independiente ------------------------------------------------
struct Ref {
  double ol, ot, orr, ob, il, it, ir, ib, t[4];
  const p::BorderGroup& g;
  explicit Ref(const p::BorderGroup& group) : g(group) {
    ol = g.outer.x; ot = g.outer.y; orr = double(g.outer.x) + g.outer.width; ob = double(g.outer.y) + g.outer.height;
    il = g.inner.x; it = g.inner.y; ir = double(g.inner.x) + g.inner.width; ib = double(g.inner.y) + g.inner.height;
    t[0] = it - ot; t[1] = orr - ir; t[2] = ob - ib; t[3] = il - ol;
  }
  // Profundidad del punto en cada lado, desde su borde exterior.
  double depth(int side, double x, double y) const {
    return side == 0 ? y - ot : side == 1 ? orr - x : side == 2 ? ob - y : x - ol;
  }
  // El lado que se queda la muestra: menor profundidad relativa entre los lados
  // con grosor; empate por el orden arriba, derecha, abajo, izquierda.
  int owner(double x, double y) const {
    int best = -1; double value = 0;
    for (int side = 0; side < 4; ++side) {
      if (!(t[side] > 0)) continue;
      const double v = depth(side, x, y) / t[side];
      if (best < 0 || v < value) { best = side; value = v; }
    }
    return best >= 0 && value <= 1 ? best : -1;
  }
  // Centros de los puntos de un lado punteado, a lo largo del lado.
  std::vector<double> dots(int side) const {
    const double length = side % 2 == 0 ? orr - ol : ob - ot, w = t[side];
    std::vector<double> centers;
    if (!(length > w)) { centers.push_back(length / 2); return centers; }
    const int n = std::max(1, int(std::lround((length - w) / (2 * w))));
    for (int k = 0; k <= n; ++k) centers.push_back(w / 2 + (length - w) * k / n);
    return centers;
  }
  // Tono de la muestra: 0 no pinta, si no el factor de color.
  double factor(int side, double x, double y) const {
    const int style = g.sides[side].style;
    const double w = t[side], d = depth(side, x, y);
    const bool top_left = side == 0 || side == 3;
    if (style == AETHER_BORDER_STYLE_SOLID) return 1;
    if (style == AETHER_BORDER_STYLE_DOTTED) {
      const double along = side % 2 == 0 ? x - ol : y - ot;
      for (double c : dots(side)) if ((along - c) * (along - c) + (d - w / 2) * (d - w / 2) <= w * w / 4) return 1;
      return 0;
    }
    if (style == AETHER_BORDER_STYLE_DOUBLE) return w < 3 ? 1 : (d < w / 3 || d >= w - w / 3 ? 1 : 0);
    if (style == AETHER_BORDER_STYLE_GROOVE || style == AETHER_BORDER_STYLE_RIDGE) {
      if (w < 2) return 1;
      const bool outer_half = d < w / 2;
      const bool outer_dark = style == AETHER_BORDER_STYLE_GROOVE ? top_left : !top_left;
      return outer_half == outer_dark ? .65 : 1.35;
    }
    if (style == AETHER_BORDER_STYLE_INSET) return top_left ? .65 : 1.35;
    if (style == AETHER_BORDER_STYLE_OUTSET) return top_left ? 1.35 : .65;
    return -1;
  }
  // Los bytes del cuadro con el grupo pintado sobre transparente.
  std::vector<std::uint8_t> frame() const {
    std::vector<std::uint8_t> out(std::size_t(W) * H * 4, 0);
    for (int y = 0; y < H; ++y)
      for (int x = 0; x < W; ++x) {
        const double l = std::max(double(x), ol), r = std::min(x + 1.0, orr), top = std::max(double(y), ot), bot = std::min(y + 1.0, ob);
        if (!(l < r && top < bot)) continue;
        double sums[4]{};
        for (int sy = 0; sy < 16; ++sy)
          for (int sx = 0; sx < 16; ++sx) {
            const double px = l + (sx + .5) * (r - l) / 16, py = top + (sy + .5) * (bot - top) / 16;
            if (px >= il && px <= ir && py >= it && py <= ib) continue;
            const int side = owner(px, py);
            if (side < 0 || !g.sides[side].present) continue;
            const auto& c = g.sides[side].color;
            double f = 1;
            if (g.sides[side].style == AETHER_BORDER_STYLE_DASHED) continue;  // no hay discontinuos aqui
            f = factor(side, px, py);
            if (!(f > 0)) continue;
            const double a = c.a;
            if (f == 1 && g.sides[side].style == AETHER_BORDER_STYLE_SOLID) { sums[0] += c.b * a; sums[1] += c.g * a; sums[2] += c.r * a; }
            else { sums[0] += std::clamp(double(c.b) * f, 0.0, 1.0) * a; sums[1] += std::clamp(double(c.g) * f, 0.0, 1.0) * a; sums[2] += std::clamp(double(c.r) * f, 0.0, 1.0) * a; }
            sums[3] += a;
          }
        const double scale = (r - l) * (bot - top) / 256;
        const auto byte = [](double v) { return unsigned(std::floor(std::clamp(v, 0.0, 1.0) * 255 + .5)); };
        const unsigned sa = byte(sums[3] * scale);
        auto* q = out.data() + (std::size_t(y) * W + x) * 4;
        for (int k = 0; k < 3; ++k) q[k] = std::uint8_t(std::min(sa, byte(sums[k] * scale)));
        q[3] = std::uint8_t(sa);
      }
    return out;
  }
};

p::BorderGroup group(p::Rect outer, double top, double right, double bottom, double left) {
  p::Rect inner{float(outer.x + left), float(outer.y + top), float(outer.width - left - right), float(outer.height - top - bottom)};
  // En float la caja interior puede salirse un ulp de la exterior cuando un
  // lado mide 0; el plan la rechaza con razon, asi que se ajusta aqui.
  while (double(inner.x) + inner.width > double(outer.x) + outer.width) inner.width = std::nextafter(inner.width, 0.f);
  while (double(inner.y) + inner.height > double(outer.y) + outer.height) inner.height = std::nextafter(inner.height, 0.f);
  return p::BorderGroup{outer, inner, {}, {}, {}};
}
const std::uint8_t* at(const std::vector<std::uint8_t>& f, int x, int y) { return f.data() + (std::size_t(y) * W + x) * 4; }
// Un color opaco sombreado como el kernel: b, g, r premultiplicados.
bool shaded(const std::uint8_t* q, p::Color c, double f) {
  const auto byte = [](double v) { return unsigned(std::floor(std::clamp(v, 0.0, 1.0) * 255 + .5)); };
  return q[0] == byte(double(c.b) * f) && q[1] == byte(double(c.g) * f) && q[2] == byte(double(c.r) * f) && q[3] == 255;
}
}  // namespace

int main() {
  std::mt19937 rng(0x5d1e5u);
  std::uniform_real_distribution<float> u(0, 1);
  const int styles[] = {AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE,
                        AETHER_BORDER_STYLE_RIDGE, AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET};
  // 1. Al azar: tramos = oraculo = referencia.
  int groups = 0; std::uint64_t pixels = 0, painted_pixels = 0, band_total = 0, dotted_band = 0, dotted_resolved = 0; int worst = 0, differing = 0;
  for (int n = 0; n < 400; ++n) {
    const auto coord = [&](float scale) { return n % 2 == 0 ? u(rng) * scale : std::floor(u(rng) * scale * 8) / 8; };
    const p::Rect outer{coord(60) - 10, coord(40) - 10, 12 + coord(150), 12 + coord(110)};
    double t[4];
    for (double& v : t) v = u(rng) < .12f ? 0 : (u(rng) < .25f ? u(rng) * 3.2 : (n % 2 == 0 ? u(rng) * 16 : std::floor(u(rng) * 128) / 8));
    if (t[1] + t[3] >= outer.width - 1 || t[0] + t[2] >= outer.height - 1) continue;
    auto g = group(outer, t[0], t[1], t[2], t[3]);
    for (auto& side : g.sides)
      side = {u(rng) < .9f, styles[std::size_t(u(rng) * 7) % 7], {u(rng), u(rng), u(rng), u(rng) < .5f ? 1.f : .3f + u(rng) * .7f}};
    if (const auto r = render({g}, false, nullptr); r.status != s::Status::ok) {
      std::fprintf(stderr, "FAIL grupo %d rechazado (%s): %g %g %g %g / %g %g %g %g\n", n, resolved::refusal_name(r.refused), outer.x, outer.y, outer.width, outer.height, g.inner.x, g.inner.y, g.inner.width, g.inner.height);
      ++failures; continue;
    }
    const auto spans = paint({g}, false), oracle = paint({g}, true), ref = Ref(g).frame();
    {
      // 4. Cobro, pixel a pixel con las definiciones de aqui.
      const Ref f(g);
      const double rl = std::max(0.0, f.ol), rr = std::min(double(W), f.orr), rt = std::max(0.0, f.ot), rb = std::min(double(H), f.ob);
      std::uint64_t band = 0, quick = 0;
      for (int y = int(std::ceil(rt)); y + 1 <= rb; ++y)
        for (int x = int(std::ceil(rl)); x + 1 <= rr; ++x) {
          const double l = x, r = x + 1.0, t = y, bt = y + 1.0;
          if (l >= f.il && r <= f.ir && t >= f.it && bt <= f.ib) { ++quick; continue; }
          int side = -1;
          if (l >= f.il && r <= f.ir && t >= f.ot && bt <= f.it) side = 0;
          else if (l >= f.il && r <= f.ir && t >= f.ib && bt <= f.ob) side = 2;
          else if (t >= f.it && bt <= f.ib && l >= f.ol && r <= f.il) side = 3;
          else if (t >= f.it && bt <= f.ib && l >= f.ir && r <= f.orr) side = 1;
          if (side < 0) continue;
          const auto& d = g.sides[side];
          if (!d.present || d.style == AETHER_BORDER_STYLE_SOLID) ++quick;
          else if (d.style != AETHER_BORDER_STYLE_DOTTED) ++band;
          else {
            // Punteado: el pixel se resuelve entero si su primera y su ultima
            // columna de muestras eligen el mismo punto (el centro mas cercano
            // de Ref::dots) y, con los extremos de las muestras, o todo el
            // rectangulo de muestras cabe en el disco o ni su punto mas cercano
            // llega. Que esa respuesta es la de las 256 muestras lo comprueban
            // los bytes contra la referencia muestra a muestra.
            const double a0 = (side % 2 == 0 ? x : y) + .5 / 16, a1 = (side % 2 == 0 ? x : y) + 15.5 / 16;
            const double d0 = side == 0 ? y + .5 / 16 - f.ot : side == 2 ? f.ob - (y + 15.5 / 16) : side == 3 ? x + .5 / 16 - f.ol : f.orr - (x + 15.5 / 16);
            const double d1 = side == 0 ? y + 15.5 / 16 - f.ot : side == 2 ? f.ob - (y + .5 / 16) : side == 3 ? x + 15.5 / 16 - f.ol : f.orr - (x + .5 / 16);
            const double origin = side % 2 == 0 ? f.ol : f.ot, w = f.t[side];
            const auto centers = f.dots(side);
            const auto nearest = [&](double u) { std::size_t k = 0; for (std::size_t i = 1; i < centers.size(); ++i) if (std::abs(u - centers[i]) <= std::abs(u - centers[k])) k = i; return k; };
            const std::size_t k0 = nearest(a0 - origin), k1 = nearest(a1 - origin);
            if (k0 == k1) {
              const double e0 = a0 - origin - centers[k0], e1 = a1 - origin - centers[k0], v0 = d0 - w / 2, v1 = d1 - w / 2;
              const double far = std::max(e0 * e0, e1 * e1) + std::max(v0 * v0, v1 * v1);
              const double near = (e0 <= 0 && e1 >= 0 ? 0 : std::min(e0 * e0, e1 * e1)) + (v0 <= 0 && v1 >= 0 ? 0 : std::min(v0 * v0, v1 * v1));
              if (far <= w * w / 4 || near > w * w / 4) { ++band; ++dotted_resolved; }
            }
            ++dotted_band;
          }
        }
      for (bool reference : {false, true}) {
        const auto r = render({g}, reference, nullptr);
        const auto ring = r.cost[s::CostKind::border_pixels], edge = r.cost[s::CostKind::border_edge_pixels], charged = r.cost[s::CostKind::dash_band_pixels];
        require(charged == band, reference ? "oraculo: dash_band_pixels = banda de los estilos por profundidad" : "tramos: dash_band_pixels = banda de los estilos por profundidad");
        require(edge == ring - quick - band, "border_edge_pixels = anillo - hueco - banda simple - banda por profundidad");
        if (charged != band || edge != ring - quick - band)
          std::fprintf(stderr, "  grupo %d: banda %llu cobrada %llu, anillo %llu rapidos %llu muestreados %llu\n", n, (unsigned long long)band,
                       (unsigned long long)charged, (unsigned long long)ring, (unsigned long long)quick, (unsigned long long)edge);
      }
      band_total += band;
    }
    require(spans == oracle, "tramos = oraculo");
    for (std::size_t i = 0; i < ref.size(); ++i) {
      const int d = std::abs(int(ref[i]) - int(oracle[i]));
      worst = std::max(worst, d); if (d) ++differing;
    }
    for (std::size_t i = 3; i < ref.size(); i += 4) if (oracle[i]) ++painted_pixels;
    pixels += ref.size() / 4; ++groups;
  }
  require(groups > 300, "grupos suficientes");
  require(worst == 0, "la referencia da los mismos bytes");
  if (worst) std::fprintf(stderr, "  %d bytes distintos, diferencia maxima %d\n", differing, worst);

  const p::Color red{.8f, .2f, .1f, 1}, blue{.1f, .3f, .9f, 1};
  // 2a. Doble de 9 px: tercio central vacio, tercios de fuera y de dentro llenos.
  {
    auto g = group({20, 20, 120, 80}, 9, 9, 9, 9);
    for (auto& side : g.sides) side = {true, AETHER_BORDER_STYLE_DOUBLE, red};
    const auto f = paint({g}, false);
    bool ok = true;
    for (int x = 40; x < 120; ++x) {
      for (int y = 20; y < 23; ++y) ok = ok && shaded(at(f, x, y), red, 1);
      for (int y = 23; y < 26; ++y) ok = ok && at(f, x, y)[3] == 0;
      for (int y = 26; y < 29; ++y) ok = ok && shaded(at(f, x, y), red, 1);
      for (int y = 91; y < 94; ++y) ok = ok && shaded(at(f, x, y), red, 1);  // abajo, tercio interior
      for (int y = 94; y < 97; ++y) ok = ok && at(f, x, y)[3] == 0;
    }
    for (int y = 40; y < 80; ++y) ok = ok && at(f, 24, y)[3] == 0 && shaded(at(f, 21, y), red, 1) && shaded(at(f, 27, y), red, 1);
    require(ok, "doble: dos franjas de un tercio y hueco en medio");
  }
  // 2b. Groove y ridge de 8 px: mitad exterior oscura arriba e izquierda.
  for (int style : {AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_RIDGE}) {
    auto g = group({20, 20, 120, 80}, 8, 8, 8, 8);
    for (auto& side : g.sides) side = {true, style, blue};
    const auto f = paint({g}, true);
    const double dark = .65, light = 1.35;
    const bool groove = style == AETHER_BORDER_STYLE_GROOVE;
    bool ok = true;
    for (int x = 40; x < 120; ++x) {
      ok = ok && shaded(at(f, x, 21), blue, groove ? dark : light) && shaded(at(f, x, 26), blue, groove ? light : dark);
      ok = ok && shaded(at(f, x, 98), blue, groove ? light : dark) && shaded(at(f, x, 93), blue, groove ? dark : light);
    }
    for (int y = 40; y < 80; ++y)
      ok = ok && shaded(at(f, 21, y), blue, groove ? dark : light) && shaded(at(f, 138, y), blue, groove ? light : dark);
    require(ok, groove ? "groove: mitades con su tono" : "ridge: mitades con su tono");
  }
  // 2c. Inset y outset de 6 px.
  for (int style : {AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET}) {
    auto g = group({20, 20, 120, 80}, 6, 6, 6, 6);
    for (auto& side : g.sides) side = {true, style, blue};
    const auto f = paint({g}, false);
    const bool inset = style == AETHER_BORDER_STYLE_INSET;
    const double tl = inset ? .65 : 1.35, br = inset ? 1.35 : .65;
    require(shaded(at(f, 80, 22), blue, tl) && shaded(at(f, 22, 60), blue, tl) && shaded(at(f, 80, 97), blue, br) && shaded(at(f, 137, 60), blue, br),
            inset ? "inset: arriba e izquierda oscuros" : "outset: arriba e izquierda claros");
  }
  // 2d. Punteado de 6 px en 102 px: (102-6)/12 = 8 tramos, 9 puntos; centro opaco
  // y punto medio entre dos puntos vacio.
  {
    auto g = group({20, 20, 102, 60}, 6, 6, 6, 6);
    for (auto& side : g.sides) side = {true, AETHER_BORDER_STYLE_DOTTED, red};
    const auto f = paint({g}, false);
    int dots = 0, gaps = 0;
    for (int k = 0; k <= 8; ++k) {
      const double c = 20 + 3 + 12.0 * k;  // centro a lo largo
      if (at(f, int(c), 23)[3] == 255) ++dots;
      if (k < 8 && at(f, int(c + 6), 23)[3] == 0) ++gaps;
    }
    require(dots == 9 && gaps == 8, "punteado: 9 puntos y 8 huecos en el lado de arriba");
    // Un punto redondo: la esquina del cuadrado que lo contiene queda vacia.
    require(at(f, 20 + 12 + 3, 23)[3] == 255 && at(f, 20 + 12, 20)[3] < 128, "punteado: puntos redondos, no cuadrados");
    // En la esquina los dos lados forman un solo punto: el pixel del centro esta lleno.
    require(at(f, 22, 22)[3] == 255 && at(f, 23, 23)[3] == 255, "punteado: punto de esquina entero");
  }
  // 2e. Umbrales: doble de 2.5 px y groove de 1.5 px pintan como solido.
  for (int style : {AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_RIDGE}) {
    const double w = style == AETHER_BORDER_STYLE_DOUBLE ? 2.5 : 1.5;
    auto g = group({20.5f, 20.25f, 120, 80}, w, w, w, w), solid = g;
    for (auto& side : g.sides) side = {true, style, red};
    for (auto& side : solid.sides) side = {true, AETHER_BORDER_STYLE_SOLID, red};
    require(paint({g}, false) == paint({solid}, false), "por debajo del umbral, solido");
  }
  // 3. Con radios se rechaza; bajo recorte redondeado, tramos = oraculo.
  {
    auto g = group({20, 20, 120, 80}, 5, 5, 5, 5);
    for (auto& side : g.sides) side = {true, AETHER_BORDER_STYLE_SOLID, red};
    g.sides[1].style = AETHER_BORDER_STYLE_DOUBLE;
    auto rounded = g;
    rounded.outer_radii = {10, 10, 10, 10, 10, 10, 10, 10}; rounded.inner_radii = {5, 5, 5, 5, 5, 5, 5, 5};
    const auto r = render({rounded}, false, nullptr);
    require(r.status != s::Status::ok && r.refused == resolved::Refusal::border_radii, "con radios: rechazo por radios");
    for (int style : {AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_INSET}) {
      g.sides[0].style = style; g.sides[2].style = AETHER_BORDER_STYLE_OUTSET; g.sides[3].style = AETHER_BORDER_STYLE_RIDGE;
      const std::vector<p::Command> clipped{p::PushClip{{15, 15, 110, 70}, {24, 24, 6, 9, 30, 18, 8, 8}}, g, p::PopClip{}};
      require(paint(clipped, false) == paint(clipped, true), "bajo recorte redondeado: tramos = oraculo");
    }
  }
  if (failures) return 1;
  std::printf("estilos de borde: %d grupos al azar (%llu pixeles, %llu pintados), tramos = oraculo = referencia; %llu pixeles de banda resueltos sin muestrear (punteado: %llu de %llu); doble, groove, ridge, inset, outset, punteado y umbrales comprobados\n",
              groups, (unsigned long long)pixels, (unsigned long long)painted_pixels, (unsigned long long)band_total,
              (unsigned long long)dotted_resolved, (unsigned long long)dotted_band);
  return 0;
}
