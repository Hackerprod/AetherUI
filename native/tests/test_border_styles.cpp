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
//  3. que bajo un recorte redondeado se pintan igual por tramos que por
//     oraculo (el punteado con radios, rechazado hasta el cuarto paso, se
//     prueba en 6);
//  4. (segundo paso) el cobro: dash_band_pixels cuenta exactamente los pixeles
//     enteros del interior de banda de un lado doble, groove, ridge, inset u
//     outset (ademas de los discontinuos, que aqui no hay), y
//     border_edge_pixels el resto del anillo que no es hueco ni banda de un lado
//     solido o ausente; contado aqui pixel a pixel, por tramos y por oraculo.
//  5. (tercer paso) doble, groove, ridge, inset y outset con radios por
//     esquina y elipticos: en 200 grupos al azar, tramos = oraculo = la
//     referencia, que aqui describe el anillo como la figura exterior menos la
//     interior (elipses normalizadas), reparte entre los dos lados de cada
//     esquina del hueco por la profundidad relativa y parte el doble y el
//     relieve por contornos redondeados intermedios (la caja encogida un tercio,
//     dos tercios o la mitad de cada grosor, con los radios exteriores menos
//     eso); y lo que se ve en una esquina circular: el hueco del doble y las
//     dos mitades del groove siguen la curva.
//  6. (cuarto paso) punteado con radios: en 200 grupos al azar con lados
//     punteados y radios por esquina, tramos = oraculo, y el oraculo da los
//     mismos bytes que la referencia en todo pixel sin muestras dudosas. La
//     referencia coloca los centros por su cuenta: la linea media como
//     poligonal fina (20000 tramos por esquina) con su longitud, el corte de
//     cada esquina por biseccion sobre la recta del vertice exterior al
//     interior, y los centros por interpolacion sobre la poligonal. Una
//     muestra es dudosa si su distancia a un centro difiere del radio en menos
//     de 1e-5 (los dos calculos del centro no son identicos bit a bit). Ademas,
//     en una esquina circular, los puntos siguen la curva y el punto del corte
//     queda entero; y un lado cuyas dos esquinas son rectas pinta los mismos
//     bytes que en el mismo grupo sin radios.
//     Tambien se cuenta aparte dash_band_pixels: los pixeles de banda que el
//     atajo resuelve enteros con los discos de la referencia.
//  7. (quinto paso) juntas en esquinas rectas con grosores distintos: en los
//     grupos de la parte 1, una referencia que parte el doble y el relieve por
//     contornos intermedios (cajas encogidas, el modelo de los navegadores) en
//     vez de por profundidad relativa da los mismos bytes que el nucleo.
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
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
  // Radios por esquina: arriba a la izquierda, arriba a la derecha, abajo a la
  // derecha, abajo a la izquierda.
  double orx[4], ory[4], irx[4], iry[4];
  bool rounded = false;
  // Quinto paso: sin radios, el doble y el relieve tambien por contornos
  // intermedios (cajas encogidas), el modelo de los navegadores.
  bool contours = false;
  const p::BorderGroup& g;
  // Cuarto paso: centros de los puntos de cada lado punteado que toca una
  // esquina exterior redondeada (en coordenadas del grupo).
  struct Pt { double x, y; };
  std::vector<Pt> rdots[4];
  bool rdotted[4]{};
  bool doubtful = false;              // redondeo de n al limite o tramo recto negativo: no se compara
  mutable std::vector<bool> unsure;   // pixeles con alguna muestra dudosa
  explicit Ref(const p::BorderGroup& group) : g(group) {
    ol = g.outer.x; ot = g.outer.y; orr = double(g.outer.x) + g.outer.width; ob = double(g.outer.y) + g.outer.height;
    il = g.inner.x; it = g.inner.y; ir = double(g.inner.x) + g.inner.width; ib = double(g.inner.y) + g.inner.height;
    t[0] = it - ot; t[1] = orr - ir; t[2] = ob - ib; t[3] = il - ol;
    const auto& o = g.outer_radii; const auto& i = g.inner_radii;
    const double ox[4]{o.top_left_x, o.top_right_x, o.bottom_right_x, o.bottom_left_x}, oy[4]{o.top_left_y, o.top_right_y, o.bottom_right_y, o.bottom_left_y};
    const double ix[4]{i.top_left_x, i.top_right_x, i.bottom_right_x, i.bottom_left_x}, iy[4]{i.top_left_y, i.top_right_y, i.bottom_right_y, i.bottom_left_y};
    for (int k = 0; k < 4; ++k) {
      orx[k] = ox[k]; ory[k] = oy[k]; irx[k] = ix[k]; iry[k] = iy[k];
      if (ox[k] != 0 || oy[k] != 0 || ix[k] != 0 || iy[k] != 0) rounded = true;
    }
    if (rounded) round_dots();
  }
  static bool round_outer(double rx, double ry) { return rx > 0 && ry > 0; }
  void round_dots() {
    static constexpr int start[]{0, 1, 3, 0}, end[]{1, 2, 2, 3};
    const double pi2 = std::acos(-1.0) / 2;
    for (int s = 0; s < 4; ++s) {
      if (!g.sides[s].present || g.sides[s].style != AETHER_BORDER_STYLE_DOTTED || !(t[s] > 0)) continue;
      if (!round_outer(orx[start[s]], ory[start[s]]) && !round_outer(orx[end[s]], ory[end[s]])) continue;
      rdotted[s] = true;
      const bool horizontal = s % 2 == 0;
      const double w = t[s], line = s == 0 ? ot + w / 2 : s == 1 ? orr - w / 2 : s == 2 ? ob - w / 2 : ol + w / 2;
      // Puntos de la poligonal de la parte de esquina de k, en el sentido del lado.
      const auto corner = [&](int k, bool at_start, std::vector<Pt>& out) -> double {
        const bool left = k == 0 || k == 3, top = k < 2;
        const double sx = left ? -1 : 1, sy = top ? -1 : 1;
        const double tv = std::max(0.0, t[left ? 3 : 1]), th = std::max(0.0, t[top ? 0 : 2]);
        const double mrx = orx[k] - tv / 2, mry = ory[k] - th / 2;
        const double vx = left ? ol : orr, vy = top ? ot : ob;
        if (!round_outer(orx[k], ory[k])) return horizontal ? (at_start ? ol + w / 2 : orr - w / 2) : (at_start ? ot + w / 2 : ob - w / 2);
        if (!(mrx > 0 && mry > 0)) return horizontal ? vx - sx * tv / 2 : vy - sy * th / 2;
        const double cx = vx - sx * orx[k], cy = vy - sy * ory[k];
        // Corte: recta del vertice exterior al interior, biseccion entre el
        // vertice medio (s = 1/2) y el punto de la recta mas cercano al centro.
        double split;
        if (th == 0 && tv == 0) split = 0;
        else if (th == 0) split = pi2;
        else if (tv == 0) split = 0;
        else {
          const double dx = -sx * tv, dy = -sy * th;
          const auto f = [&](double u) { const double a = (vx + u * dx - cx) / mrx, b = (vy + u * dy - cy) / mry; return a * a + b * b; };
          const double nx = dx / mrx, ny = dy / mry, px = (vx - cx) / mrx, py = (vy - cy) / mry;
          double lo = .5, hi = -(px * nx + py * ny) / (nx * nx + ny * ny);
          for (int i = 0; i < 200; ++i) { const double m = (lo + hi) / 2; if (f(m) > 1) lo = m; else hi = m; }
          const double qx = vx + lo * dx, qy = vy + lo * dy;
          split = std::atan2(sy * (qy - cy) / mry, sx * (qx - cx) / mrx);
        }
        // Del corte al tramo recto (al principio del lado) o al reves (al final).
        const double from = at_start ? split : (horizontal ? pi2 : 0), to = at_start ? (horizontal ? pi2 : 0) : split;
        const int N = 20000;
        for (int i = 0; i <= N; ++i) {
          const double phi = from + (to - from) * i / N;
          out.push_back({cx + sx * mrx * std::cos(phi), cy + sy * mry * std::sin(phi)});
        }
        return horizontal ? cx : cy;
      };
      std::vector<Pt> a, z;
      const double s0 = corner(start[s], true, a), s1 = corner(end[s], false, z);
      if (!(s1 >= s0)) { doubtful = true; continue; }
      std::vector<Pt> path = a;
      const Pt p0 = horizontal ? Pt{s0, line} : Pt{line, s0}, p1 = horizontal ? Pt{s1, line} : Pt{line, s1};
      if (path.empty()) path.push_back(p0);
      if (z.empty()) path.push_back(p1); else path.insert(path.end(), z.begin(), z.end());
      std::vector<double> len(path.size(), 0);
      for (std::size_t i = 1; i < path.size(); ++i) len[i] = len[i - 1] + std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y);
      const double S = len.back();
      if (!(S > 0)) { rdots[s].push_back(path[0]); continue; }
      const double ratio = S / (2 * w), frac = ratio - std::floor(ratio);
      if (std::abs(frac - .5) < 1e-6) doubtful = true;
      const int n = std::max(1, int(std::floor(ratio + .5)));
      std::size_t j = 1;
      for (int k = 0; k <= n; ++k) {
        const double c = S * k / n;
        while (j + 1 < path.size() && len[j] < c) ++j;
        const double seg = len[j] - len[j - 1], f = seg > 0 ? std::clamp((c - len[j - 1]) / seg, 0.0, 1.0) : 0;
        rdots[s].push_back({path[j - 1].x + f * (path[j].x - path[j - 1].x), path[j - 1].y + f * (path[j].y - path[j - 1].y)});
      }
    }
  }
  // 1 pinta, 0 no, -1 dudosa.
  int dotted_round(int side, double x, double y) const {
    const double r = t[side] / 2;
    bool in = false;
    for (const auto& c : rdots[side]) {
      const double d = std::hypot(x - c.x, y - c.y);
      if (std::abs(d - r) < 1e-5) return -1;
      if (d < r) in = true;
    }
    return in ? 1 : 0;
  }
  // Caja (l,t)-(r,b) con radios por esquina: dentro si esta en la caja y, en la
  // caja de una esquina con los dos radios, dentro de su elipse.
  static bool in_round(double l, double t, double r, double b, const double* rx, const double* ry, double x, double y) {
    if (!(r > l && b > t) || x < l || x > r || y < t || y > b) return false;
    for (int k = 0; k < 4; ++k) {
      if (!(rx[k] > 0 && ry[k] > 0)) continue;
      const bool left = k == 0 || k == 3, top = k < 2;
      const double cx = left ? l + rx[k] : r - rx[k], cy = top ? t + ry[k] : b - ry[k];
      if ((left ? x < cx : x > cx) && (top ? y < cy : y > cy)) {
        const double a = (x - cx) / rx[k], c = (y - cy) / ry[k];
        if (a * a + c * c > 1) return false;
      }
    }
    return true;
  }
  // El contorno a amount[lado] de cada lado: la caja encogida eso y cada radio
  // exterior menos lo que encoge el lado que lo acorta (horizontal: izquierda o
  // derecha; vertical: arriba o abajo), sin bajar de 0.
  bool in_contour(const double* amount, double x, double y) const {
    const double rx[4]{std::max(0.0, orx[0] - amount[3]), std::max(0.0, orx[1] - amount[1]), std::max(0.0, orx[2] - amount[1]), std::max(0.0, orx[3] - amount[3])};
    const double ry[4]{std::max(0.0, ory[0] - amount[0]), std::max(0.0, ory[1] - amount[0]), std::max(0.0, ory[2] - amount[2]), std::max(0.0, ory[3] - amount[2])};
    return in_round(ol + amount[3], ot + amount[0], orr - amount[1], ob - amount[2], rx, ry, x, y);
  }
  // Con radios: fuera de la caja interior, como sin radios; dentro, solo en la
  // caja de una esquina del hueco, el de los dos lados de esa esquina con menor
  // profundidad relativa (empate: el de indice menor).
  int owner_rounded(double x, double y) const {
    if (!(x > il && x < ir && y > it && y < ib)) return owner(x, y);
    int k = -1;
    if (x < il + irx[0] && y < it + iry[0]) k = 0;
    else if (x > ir - irx[1] && y < it + iry[1]) k = 1;
    else if (x > ir - irx[2] && y > ib - iry[2]) k = 2;
    else if (x < il + irx[3] && y > ib - iry[3]) k = 3;
    if (k < 0) return -1;
    int best = -1; double value = 0;
    for (int side : {std::min(k, (k + 3) % 4), std::max(k, (k + 3) % 4)}) {
      if (!(t[side] > 0)) continue;
      const double v = depth(side, x, y) / t[side];
      if (best < 0 || v < value) { best = side; value = v; }
    }
    return best;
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
    if (style == AETHER_BORDER_STYLE_DOTTED && rdotted[side]) return dotted_round(side, x, y);
    if (style == AETHER_BORDER_STYLE_DOTTED) {
      const double along = side % 2 == 0 ? x - ol : y - ot;
      for (double c : dots(side)) if ((along - c) * (along - c) + (d - w / 2) * (d - w / 2) <= w * w / 4) return 1;
      return 0;
    }
    if (style == AETHER_BORDER_STYLE_DOUBLE) {
      if (w < 3) return 1;
      if (!rounded && !contours) return d < w / 3 || d >= w - w / 3 ? 1 : 0;
      const double outer[4]{t[0] / 3, t[1] / 3, t[2] / 3, t[3] / 3}, inner[4]{t[0] - t[0] / 3, t[1] - t[1] / 3, t[2] - t[2] / 3, t[3] - t[3] / 3};
      return !in_contour(outer, x, y) || in_contour(inner, x, y) ? 1 : 0;
    }
    if (style == AETHER_BORDER_STYLE_GROOVE || style == AETHER_BORDER_STYLE_RIDGE) {
      if (w < 2) return 1;
      const double half[4]{t[0] / 2, t[1] / 2, t[2] / 2, t[3] / 2};
      const bool outer_half = rounded || contours ? !in_contour(half, x, y) : d < w / 2;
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
    unsure.assign(std::size_t(W) * H, false);
    for (int y = 0; y < H; ++y)
      for (int x = 0; x < W; ++x) {
        const double l = std::max(double(x), ol), r = std::min(x + 1.0, orr), top = std::max(double(y), ot), bot = std::min(y + 1.0, ob);
        if (!(l < r && top < bot)) continue;
        double sums[4]{};
        for (int sy = 0; sy < 16; ++sy)
          for (int sx = 0; sx < 16; ++sx) {
            const double px = l + (sx + .5) * (r - l) / 16, py = top + (sy + .5) * (bot - top) / 16;
            int side;
            if (rounded) {
              if (!in_round(ol, ot, orr, ob, orx, ory, px, py) || in_round(il, it, ir, ib, irx, iry, px, py)) continue;
              side = owner_rounded(px, py);
            } else {
              if (px >= il && px <= ir && py >= it && py <= ib) continue;
              side = owner(px, py);
            }
            if (side < 0 || !g.sides[side].present) continue;
            const auto& c = g.sides[side].color;
            double f = 1;
            if (g.sides[side].style == AETHER_BORDER_STYLE_DASHED) continue;  // no hay discontinuos aqui
            f = factor(side, px, py);
            if (f < 0) { unsure[std::size_t(y) * W + x] = true; continue; }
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
  int contour_worst = 0, uneven_joins = 0;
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
      // 7. (quinto paso) Juntas en esquinas rectas con grosores distintos: la
      // referencia por contornos intermedios (cajas encogidas un tercio, dos
      // tercios o la mitad del grosor de cada lado, como los navegadores) da
      // los mismos bytes que el reparto por profundidad relativa del nucleo.
      // En una esquina recta la diagonal de la propiedad pasa por el vertice de
      // cada caja encogida, asi que las dos franjas se encuentran en ella.
      Ref c(g); c.contours = true;
      const auto by_contours = c.frame();
      int here = 0;
      for (std::size_t k = 0; k < by_contours.size(); ++k) here = std::max(here, std::abs(int(by_contours[k]) - int(oracle[k])));
      contour_worst = std::max(contour_worst, here);
      static constexpr int a[]{0, 0, 2, 2}, b[]{3, 1, 1, 3};
      const auto layered = [&](int k) { const auto& d = g.sides[k]; return d.present && ((d.style == AETHER_BORDER_STYLE_DOUBLE && t[k] >= 3) ||
                                         ((d.style == AETHER_BORDER_STYLE_GROOVE || d.style == AETHER_BORDER_STYLE_RIDGE) && t[k] >= 2)); };
      for (int k = 0; k < 4; ++k) if (layered(a[k]) && layered(b[k]) && std::abs(t[a[k]] - t[b[k]]) > .5) ++uneven_joins;
    }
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
  require(contour_worst == 0, "juntas: la referencia por contornos intermedios da los mismos bytes que el nucleo");
  require(uneven_joins > 50, "juntas: esquinas rectas entre doble o relieve de grosores distintos suficientes");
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
  // 3. Bajo recorte redondeado, tramos = oraculo.
  {
    auto g = group({20, 20, 120, 80}, 5, 5, 5, 5);
    for (auto& side : g.sides) side = {true, AETHER_BORDER_STYLE_SOLID, red};
    g.sides[1].style = AETHER_BORDER_STYLE_DOUBLE;
    for (int style : {AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_INSET}) {
      g.sides[0].style = style; g.sides[2].style = AETHER_BORDER_STYLE_OUTSET; g.sides[3].style = AETHER_BORDER_STYLE_RIDGE;
      const std::vector<p::Command> clipped{p::PushClip{{15, 15, 110, 70}, {24, 24, 6, 9, 30, 18, 8, 8}}, g, p::PopClip{}};
      require(paint(clipped, false) == paint(clipped, true), "bajo recorte redondeado: tramos = oraculo");
    }
  }
  // 5. Con radios (tercer paso): doble, groove, ridge, inset y outset.
  int rounded_groups = 0; std::uint64_t rounded_painted = 0; int rounded_worst = 0;
  {
    const int round_styles[] = {AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE,
                                AETHER_BORDER_STYLE_RIDGE, AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET};
    for (int n = 0; n < 200; ++n) {
      const auto coord = [&](float scale) { return n % 2 == 0 ? u(rng) * scale : std::floor(u(rng) * scale * 8) / 8; };
      const p::Rect outer{coord(50) - 8, coord(30) - 8, 30 + coord(140), 30 + coord(100)};
      double t[4];
      for (double& v : t) v = u(rng) < .1f ? 0 : (u(rng) < .25f ? u(rng) * 3.2 : (n % 2 == 0 ? u(rng) * 14 : std::floor(u(rng) * 112) / 8));
      if (t[1] + t[3] >= outer.width - 1 || t[0] + t[2] >= outer.height - 1) continue;
      auto g = group(outer, t[0], t[1], t[2], t[3]);
      for (auto& side : g.sides)
        side = {u(rng) < .9f, round_styles[std::size_t(u(rng) * 6) % 6], {u(rng), u(rng), u(rng), u(rng) < .5f ? 1.f : .3f + u(rng) * .7f}};
      // Radios por esquina: a veces 0, a veces circulares, a veces elipticos;
      // cada uno por debajo de la mitad del lado, asi que caben.
      float rx[4], ry[4];
      for (int k = 0; k < 4; ++k) {
        const float pick = u(rng);
        rx[k] = pick < .15f ? 0 : u(rng) * outer.width * .49f;
        ry[k] = pick < .15f ? 0 : pick < .55f ? std::min(rx[k], outer.height * .49f) : u(rng) * outer.height * .49f;
      }
      auto& o = g.outer_radii;
      o.top_left_x = rx[0]; o.top_left_y = ry[0]; o.top_right_x = rx[1]; o.top_right_y = ry[1];
      o.bottom_right_x = rx[2]; o.bottom_right_y = ry[2]; o.bottom_left_x = rx[3]; o.bottom_left_y = ry[3];
      // Radios interiores por la regla de CSS: el exterior menos el grosor del
      // lado que lo acorta, sin bajar de 0.
      const auto less = [](float r, double w) { return float(std::max(0.0, double(r) - w)); };
      auto& i = g.inner_radii;
      i.top_left_x = less(rx[0], t[3]); i.top_left_y = less(ry[0], t[0]); i.top_right_x = less(rx[1], t[1]); i.top_right_y = less(ry[1], t[0]);
      i.bottom_right_x = less(rx[2], t[1]); i.bottom_right_y = less(ry[2], t[2]); i.bottom_left_x = less(rx[3], t[3]); i.bottom_left_y = less(ry[3], t[2]);
      if (const auto r = render({g}, false, nullptr); r.status != s::Status::ok) {
        std::fprintf(stderr, "FAIL grupo redondeado %d rechazado (%s)\n", n, resolved::refusal_name(r.refused));
        ++failures; continue;
      }
      const auto spans = paint({g}, false), oracle = paint({g}, true), ref = Ref(g).frame();
      require(spans == oracle, "con radios: tramos = oraculo");
      int worst_here = 0;
      for (std::size_t k = 0; k < ref.size(); ++k) worst_here = std::max(worst_here, std::abs(int(ref[k]) - int(oracle[k])));
      if (worst_here) std::fprintf(stderr, "  grupo redondeado %d: diferencia maxima %d con la referencia\n", n, worst_here);
      rounded_worst = std::max(rounded_worst, worst_here);
      for (std::size_t k = 3; k < ref.size(); k += 4) if (oracle[k]) ++rounded_painted;
      ++rounded_groups;
    }
    require(rounded_groups > 150, "con radios: grupos suficientes");
    require(rounded_worst == 0, "con radios: la referencia da los mismos bytes");
  }
  // 5b. Esquina circular de radio 30 en un doble de 9 px: centro de la esquina en
  // (50, 50); por la diagonal, de 30 a 27 pinta, de 27 a 24 es hueco y de 24 a 21
  // pinta (los contornos a un tercio y dos tercios son circulos concentricos).
  {
    auto g = group({20, 20, 120, 100}, 9, 9, 9, 9);
    for (auto& side : g.sides) side = {true, AETHER_BORDER_STYLE_DOUBLE, red};
    g.outer_radii.top_left_x = g.outer_radii.top_left_y = 30;
    g.inner_radii.top_left_x = g.inner_radii.top_left_y = 21;
    const auto f = paint({g}, false);
    require(shaded(at(f, 29, 29), red, 1), "doble con radio: tercio exterior lleno en la curva");
    require(at(f, 31, 31)[3] == 0, "doble con radio: hueco central en la curva");
    require(shaded(at(f, 34, 34), red, 1), "doble con radio: tercio interior lleno en la curva");
    require(f == paint({g}, true), "doble con radio: tramos = oraculo");
  }
  // 5c. Groove y ridge de 8 px con radio 24: centro en (44, 44), mitad exterior de
  // 24 a 20 y mitad interior de 20 a 16.
  for (int style : {AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_RIDGE}) {
    auto g = group({20, 20, 120, 100}, 8, 8, 8, 8);
    for (auto& side : g.sides) side = {true, style, red};
    g.outer_radii.top_left_x = g.outer_radii.top_left_y = 24;
    g.inner_radii.top_left_x = g.inner_radii.top_left_y = 16;
    const auto f = paint({g}, false);
    const double outer = style == AETHER_BORDER_STYLE_GROOVE ? .65 : 1.35, inner = style == AETHER_BORDER_STYLE_GROOVE ? 1.35 : .65;
    require(shaded(at(f, 28, 28), red, outer), "relieve con radio: mitad exterior en la curva");
    require(shaded(at(f, 31, 31), red, inner), "relieve con radio: mitad interior en la curva");
  }
  // 6. Punteado con radios (cuarto paso).
  int dotted_moved = 0, dotted_moved_worst = 0;
  int dotted_groups = 0, dotted_skipped = 0; std::uint64_t dotted_band_total = 0, dotted_band_unsure = 0, dotted_painted = 0, dotted_unsure = 0, dotted_compared = 0; int dotted_worst = 0;
  {
    const int round_styles[] = {AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DOUBLE,
                                AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_INSET};
    for (int n = 0; n < 200; ++n) {
      const auto coord = [&](float scale) { return n % 2 == 0 ? u(rng) * scale : std::floor(u(rng) * scale * 8) / 8; };
      const p::Rect outer{coord(50) - 8, coord(30) - 8, 30 + coord(140), 30 + coord(100)};
      double t[4];
      for (double& v : t) v = u(rng) < .1f ? 0 : (u(rng) < .2f ? .5 + u(rng) * 2.7 : (n % 2 == 0 ? 1 + u(rng) * 13 : std::floor(8 + u(rng) * 104) / 8));
      if (t[1] + t[3] >= outer.width - 1 || t[0] + t[2] >= outer.height - 1) continue;
      auto g = group(outer, t[0], t[1], t[2], t[3]);
      for (auto& side : g.sides)
        side = {u(rng) < .92f, round_styles[std::size_t(u(rng) * 6) % 6], {u(rng), u(rng), u(rng), u(rng) < .5f ? 1.f : .3f + u(rng) * .7f}};
      g.sides[std::size_t(n % 4)] = {true, AETHER_BORDER_STYLE_DOTTED, g.sides[std::size_t(n % 4)].color};
      // Un lado de grosor 0 sale en float con unas millonesimas: punteado con
      // radios de menos de 1/64 de pixel se rechaza (como el discontinuo).
      for (int k = 0; k < 4; ++k) if (t[k] == 0 && g.sides[k].style == AETHER_BORDER_STYLE_DOTTED) g.sides[k].style = AETHER_BORDER_STYLE_SOLID;
      if (t[n % 4] == 0) t[n % 4] = 2, g = [&] { auto h = group(outer, t[0], t[1], t[2], t[3]); h.sides = g.sides; h.sides[std::size_t(n % 4)].style = AETHER_BORDER_STYLE_DOTTED; return h; }();
      float rx[4], ry[4];
      for (int k = 0; k < 4; ++k) {
        const float pick = u(rng);
        rx[k] = pick < .15f ? 0 : u(rng) * outer.width * .49f;
        ry[k] = pick < .15f ? 0 : pick < .55f ? std::min(rx[k], outer.height * .49f) : u(rng) * outer.height * .49f;
      }
      if (rx[n % 4] == 0) { rx[n % 4] = outer.width * .3f; ry[n % 4] = outer.height * .25f; }  // al menos una esquina curva
      auto& o = g.outer_radii;
      o.top_left_x = rx[0]; o.top_left_y = ry[0]; o.top_right_x = rx[1]; o.top_right_y = ry[1];
      o.bottom_right_x = rx[2]; o.bottom_right_y = ry[2]; o.bottom_left_x = rx[3]; o.bottom_left_y = ry[3];
      const auto less = [](float r, double w) { return float(std::max(0.0, double(r) - w)); };
      auto& i = g.inner_radii;
      i.top_left_x = less(rx[0], t[3]); i.top_left_y = less(ry[0], t[0]); i.top_right_x = less(rx[1], t[1]); i.top_right_y = less(ry[1], t[0]);
      i.bottom_right_x = less(rx[2], t[1]); i.bottom_right_y = less(ry[2], t[2]); i.bottom_left_x = less(rx[3], t[3]); i.bottom_left_y = less(ry[3], t[2]);
      const Ref ref(g);
      const auto r = render({g}, false, nullptr);
      if (ref.doubtful) {
        // Tramo recto negativo: el plan lo rechaza por radios; redondeo de n al
        // limite: no se compara con la referencia.
        ++dotted_skipped;
        if (r.status != s::Status::ok) require(r.refused == resolved::Refusal::border_radii, "punteado con radios: rechazo por radios si las esquinas se pisan");
        continue;
      }
      const auto dump = [&] {
        std::fprintf(stderr, "    caja %.9g %.9g %.9g %.9g grosores %.9g %.9g %.9g %.9g\n", outer.x, outer.y, outer.width, outer.height, t[0], t[1], t[2], t[3]);
        for (int k = 0; k < 4; ++k) std::fprintf(stderr, "    lado %d: %d estilo %d; esquina %d: %.9g %.9g\n", k, int(g.sides[k].present), g.sides[k].style, k, rx[k], ry[k]);
      };
      if (r.status != s::Status::ok) {
        std::fprintf(stderr, "FAIL punteado redondeado %d rechazado (%s)\n", n, resolved::refusal_name(r.refused)); dump();
        ++failures; continue;
      }
      const auto spans = paint({g}, false), oracle = paint({g}, true), bytes = ref.frame();
      require(spans == oracle, "punteado con radios: tramos = oraculo");
      int worst_here = 0;
      for (std::size_t k = 0; k < bytes.size(); ++k) {
        if (ref.unsure[k / 4]) continue;
        worst_here = std::max(worst_here, std::abs(int(bytes[k]) - int(oracle[k])));
      }
      for (std::size_t k = 0; k < ref.unsure.size(); ++k) { if (ref.unsure[k]) ++dotted_unsure; else ++dotted_compared; }
      if (worst_here) {
        std::fprintf(stderr, "  punteado redondeado %d: diferencia maxima %d con la referencia\n", n, worst_here); dump();
        int shown = 0;
        for (std::size_t k = 0; k < bytes.size() && shown < 6; k += 4)
          if (!ref.unsure[k / 4] && bytes[k + 3] != oracle[k + 3]) { std::fprintf(stderr, "    pixel %zu %zu: ref %d oraculo %d\n", (k / 4) % W, (k / 4) / W, bytes[k + 3], oracle[k + 3]); ++shown; }
      }
      dotted_worst = std::max(dotted_worst, worst_here);
      if (n % 2 == 1) {
        // Sexto paso: el mismo grupo pintado bajo una traslacion. El atajo de
        // los huecos del punteado mira las muestras menos el desplazamiento;
        // se compara con la referencia del grupo movido a mano (solo si el
        // movimiento es exacto en float, para que las dos geometrias sean la
        // misma).
        const double dx = (n % 8) - 3.5, dy = 2.25 - (n % 5);
        auto h = g;
        const auto shift = [&](p::Rect& q) {
          const float x = float(double(q.x) + dx), y = float(double(q.y) + dy);
          const bool exact = double(x) == double(q.x) + dx && double(y) == double(q.y) + dy;
          q.x = x; q.y = y; return exact;
        };
        const bool exact_outer = shift(h.outer), exact_inner = shift(h.inner);
        if (exact_outer && exact_inner) {
          const Ref moved(h);
          if (!moved.doubtful) {
            const std::vector<p::Command> commands{p::PushTransform{{1, 0, 0, 1, float(dx), float(dy)}}, g, p::PopTransform{}};
            const auto moved_oracle = paint(commands, true), moved_bytes = moved.frame();
            require(paint(commands, false) == moved_oracle, "punteado con radios trasladado: tramos = oraculo");
            int worst_moved = 0;
            for (std::size_t k = 0; k < moved_bytes.size(); ++k)
              if (!moved.unsure[k / 4]) worst_moved = std::max(worst_moved, std::abs(int(moved_bytes[k]) - int(moved_oracle[k])));
            if (worst_moved) { std::fprintf(stderr, "  punteado redondeado %d trasladado %g %g: diferencia maxima %d\n", n, dx, dy, worst_moved); dump(); }
            dotted_moved_worst = std::max(dotted_moved_worst, worst_moved);
            ++dotted_moved;
          }
        }
      }
      {
        s::rounded_dot::Dots d;
        s::rounded_dot::make(g, 4096, d);
        require(r.cost[s::CostKind::dot_centers] == d.evaluations, "punteado con radios: se cobran los centros y las esquinas medias");
      }
      {
        // dash_band_pixels contado aqui: interior de banda fuera de las cajas de
        // esquina; doble y relieve, enteros; punteado, los pixeles cuyas 256
        // muestras resuelve el atajo: con radios, ningun centro de la
        // referencia a menos de t/2 + 1/1024 a lo largo del lado (0) o uno solo
        // y los extremos de las muestras dentro o fuera de su disco; sin radios,
        // la regla de la parte 4. Cerca de un umbral el pixel es dudoso.
        std::uint64_t band = 0, unsure_band = 0;
        const double bl[] = {ref.ol, ref.orr - ref.orx[1], ref.orr - ref.orx[2], ref.ol}, bt[] = {ref.ot, ref.ot, ref.ob - ref.ory[2], ref.ob - ref.ory[3]};
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
          const double l = x, rr = x + 1.0, tp = y, bb = y + 1.0;
          if (!(l >= ref.ol && rr <= ref.orr && tp >= ref.ot && bb <= ref.ob)) continue;
          bool corner = false;
          for (int k = 0; k < 4; ++k)
            if (ref.orx[k] > 0 && ref.ory[k] > 0 && l < bl[k] + ref.orx[k] && rr > bl[k] && tp < bt[k] + ref.ory[k] && bb > bt[k]) corner = true;
          if (corner) continue;
          int side = -1;
          if (l >= ref.il && rr <= ref.ir) { if (tp >= ref.ot && bb <= ref.it) side = 0; else if (tp >= ref.ib && bb <= ref.ob) side = 2; }
          if (side < 0 && tp >= ref.it && bb <= ref.ib) { if (l >= ref.ol && rr <= ref.il) side = 3; else if (l >= ref.ir && rr <= ref.orr) side = 1; }
          if (side < 0 || !g.sides[side].present) continue;
          const int style = g.sides[side].style;
          if (style == AETHER_BORDER_STYLE_DOUBLE || style == AETHER_BORDER_STYLE_GROOVE || style == AETHER_BORDER_STYLE_INSET) { ++band; continue; }
          if (style != AETHER_BORDER_STYLE_DOTTED) continue;
          const double x0 = x + .5 / 16, x1 = x + 15.5 / 16, y0 = y + .5 / 16, y1 = y + 15.5 / 16, w = ref.t[side], r2 = w * w / 4;
          const bool h = side % 2 == 0;
          const auto decide = [&](double far, double near) {
            if (std::abs(far - r2) < 1e-6 || std::abs(near - r2) < 1e-6) ++unsure_band;
            if (far <= r2 || near > r2) ++band;
          };
          if (ref.rdotted[side]) {
            const double a0 = h ? x0 : y0, a1 = h ? x1 : y1, reach = w / 2 + 1.0 / 1024;
            int found = 0; double cx = 0, cy = 0; bool close = false;
            for (const auto& c : ref.rdots[side]) {
              const double along = h ? c.x : c.y;
              if (std::abs(along - (a0 - reach)) < 1e-6 || std::abs(along - (a1 + reach)) < 1e-6) close = true;
              if (along >= a0 - reach && along <= a1 + reach) { ++found; cx = c.x; cy = c.y; }
            }
            if (close) ++unsure_band;
            if (found == 0) { ++band; continue; }
            if (found > 1) continue;
            const double ea = x0 - cx, eb = x1 - cx, va = y0 - cy, vb = y1 - cy;
            decide(std::max(ea * ea, eb * eb) + std::max(va * va, vb * vb),
                   (ea <= 0 && eb >= 0 ? 0 : std::min(ea * ea, eb * eb)) + (va <= 0 && vb >= 0 ? 0 : std::min(va * va, vb * vb)));
          } else {
            const double a0 = h ? x0 : y0, a1 = h ? x1 : y1;
            const double d0 = side == 0 ? y0 - ref.ot : side == 2 ? ref.ob - y1 : side == 3 ? x0 - ref.ol : ref.orr - x1;
            const double d1 = side == 0 ? y1 - ref.ot : side == 2 ? ref.ob - y0 : side == 3 ? x1 - ref.ol : ref.orr - x0;
            const double origin = h ? ref.ol : ref.ot;
            const auto centers = ref.dots(side);
            const auto nearest = [&](double v) { std::size_t k = 0; for (std::size_t i = 1; i < centers.size(); ++i) if (std::abs(v - centers[i]) <= std::abs(v - centers[k])) k = i; return k; };
            const std::size_t k0 = nearest(a0 - origin), k1 = nearest(a1 - origin);
            if (k0 != k1) continue;
            const double e0 = a0 - origin - centers[k0], e1 = a1 - origin - centers[k0], v0 = d0 - w / 2, v1 = d1 - w / 2;
            decide(std::max(e0 * e0, e1 * e1) + std::max(v0 * v0, v1 * v1),
                   (e0 <= 0 && e1 >= 0 ? 0 : std::min(e0 * e0, e1 * e1)) + (v0 <= 0 && v1 >= 0 ? 0 : std::min(v0 * v0, v1 * v1)));
          }
        }
        const auto charged = r.cost[s::CostKind::dash_band_pixels];
        const auto gap = charged > band ? charged - band : band - charged;
        if (gap > unsure_band) {
          std::fprintf(stderr, "  punteado redondeado %d: banda cobrada %llu, contada %llu (%llu dudosos)\n", n, (unsigned long long)charged,
                       (unsigned long long)band, (unsigned long long)unsure_band);
          dump();
        }
        require(gap <= unsure_band, "punteado con radios: dash_band_pixels = interior de banda resuelto entero, contado aqui");
        dotted_band_total += charged; dotted_band_unsure += unsure_band;
      }
      for (std::size_t k = 3; k < oracle.size(); k += 4) if (oracle[k]) ++dotted_painted;
      ++dotted_groups;
    }
    require(dotted_groups > 150, "punteado con radios: grupos suficientes");
    require(dotted_moved > 40, "punteado con radios trasladado: grupos suficientes");
    require(dotted_moved_worst == 0, "punteado con radios trasladado: la referencia del grupo movido da los mismos bytes");
    require(dotted_worst == 0, "punteado con radios: la referencia da los mismos bytes fuera de los pixeles dudosos");
    require(dotted_unsure * 1000 < dotted_compared, "punteado con radios: menos de 1 de cada 1000 pixeles dudosos");
  }
  // 6b. Esquina circular de radio 30 en un punteado de 6 px (solo arriba a la
  // izquierda redondeada). Linea media: circulo de radio 27 con centro en
  // (50, 50). El corte (diagonal) cae en (30.91, 30.91): ahi hay un punto
  // entero. Lado de arriba: arco de 27 * pi / 4 = 21.21 y recta de 50 a 137,
  // S = 108.21, n = 9, paso 12.02; el segundo punto, a 12.02 de arco del corte,
  // en (40.99, 24.55), y entre los dos, en (35.6, 27.2), hueco dentro del anillo.
  {
    auto g = group({20, 20, 120, 100}, 6, 6, 6, 6);
    for (auto& side : g.sides) side = {true, AETHER_BORDER_STYLE_DOTTED, red};
    auto round = g;
    round.outer_radii.top_left_x = round.outer_radii.top_left_y = 30;
    round.inner_radii.top_left_x = round.inner_radii.top_left_y = 24;
    const auto f = paint({round}, false);
    require(f == paint({round}, true), "punteado con radio: tramos = oraculo");
    require(at(f, 30, 30)[3] == 255, "punteado con radio: punto entero en el corte de la esquina");
    require(at(f, 40, 24)[3] == 255, "punteado con radio: el siguiente punto sigue la curva");
    require(at(f, 35, 27)[3] == 0, "punteado con radio: hueco entre puntos dentro del anillo");
    require(at(f, 21, 21)[3] == 0 && at(f, 23, 23)[3] == 0, "punteado con radio: nada en la esquina recta que ya no esta");
    // Los lados de abajo y de la derecha tienen sus dos esquinas rectas: los
    // mismos bytes que sin radios (border_math::dot tal cual).
    const auto straight = paint({g}, false);
    bool same = true;
    for (int y = 0; y < H; ++y)
      for (int x = 0; x < W; ++x)
        if ((y >= 114 && x >= 60) || (x >= 134 && y >= 60))
          for (int c = 0; c < 4; ++c) same = same && at(f, x, y)[c] == at(straight, x, y)[c];
    require(same, "punteado con radio: un lado de esquinas rectas pinta como sin radios");
  }
  // 6c. (sexto paso) Pixeles de banda a caballo de dos discos. Solo salen
  // cuando el paso queda bastante por debajo de 2t y la ventana de un pixel
  // (15/16 + t) alcanza dos centros: punteado de 1 px con radio 1 o 2 en
  // cajas cortas (n redondea hacia arriba). El atajo de un solo disco no debe
  // tomarlos; la referencia, los tramos y el oraculo dan los mismos bytes.
  int two_disk_pixels = 0, two_disk_groups = 0, two_disk_worst = 0;
  for (const double rr : {1.0, 2.0})
    for (double w = 6; w <= 25; w += .125) {
      const double t = 1;
      auto g = group({10.25f, 12, float(w), 22}, t, t, t, t);
      for (auto& side : g.sides) side = {true, AETHER_BORDER_STYLE_DOTTED, red};
      auto& o = g.outer_radii; o.top_left_x = o.top_left_y = o.top_right_x = o.top_right_y = o.bottom_right_x = o.bottom_right_y = o.bottom_left_x = o.bottom_left_y = float(rr);
      auto& i = g.inner_radii;
      i.top_left_x = i.top_left_y = i.top_right_x = i.top_right_y = i.bottom_right_x = i.bottom_right_y = i.bottom_left_x = i.bottom_left_y = float(rr - t);
      const Ref ref(g);
      if (ref.doubtful) continue;
      const auto spans = paint({g}, false), oracle = paint({g}, true), bytes = ref.frame();
      require(spans == oracle, "punteado fino con radios: tramos = oraculo");
      for (std::size_t k = 0; k < bytes.size(); ++k)
        if (!ref.unsure[k / 4]) two_disk_worst = std::max(two_disk_worst, std::abs(int(bytes[k]) - int(oracle[k])));
      s::rounded_dot::Dots d;
      s::rounded_dot::make(g, 4096, d);
      for (int y = int(std::ceil(ref.ot)); y + 1 <= ref.it; ++y)
        for (int x = int(std::ceil(ref.ol + rr)); x + 1 <= ref.orr - rr; ++x) {
          double cx = 0, cy = 0;
          if (s::rounded_dot::only(d, 0, x + .5 / 16, x + 15.5 / 16, cx, cy) == 2) ++two_disk_pixels;
        }
      ++two_disk_groups;
    }
  if (two_disk_pixels <= 15 || two_disk_groups <= 100) std::fprintf(stderr, "  punteado fino: %d grupos, %d pixeles con dos discos\n", two_disk_groups, two_disk_pixels);
  require(two_disk_groups > 100, "punteado fino con radios: grupos suficientes");
  require(two_disk_pixels > 15, "punteado fino con radios: hay pixeles de banda con dos discos candidatos");
  require(two_disk_worst == 0, "punteado fino con radios: la referencia da los mismos bytes fuera de los pixeles dudosos");
  // 6d. (sexto paso) Radio interior de arriba a la izquierda que ocupa todo el
  // ancho de la caja interior (56 x 10 por fuera, 52 x 6 por dentro) y lado
  // derecho solido: los pixeles que cruzan el borde derecho de la caja
  // interior bajo su borde de arriba estan en la esquina del hueco de arriba a
  // la izquierda, pero sus muestras de la derecha son del lado derecho. El
  // atajo de los huecos tiene que verlo por el cuadrilatero de ese lado (caja
  // en x = 20,5 para que el borde interior derecho, 76,5, corte un pixel).
  {
    auto g = group({20.5f, 20, 60, 50}, 4, 4, 4, 4);
    for (auto& side : g.sides) side = {true, AETHER_BORDER_STYLE_DOTTED, red};
    g.sides[1].style = AETHER_BORDER_STYLE_SOLID;
    g.outer_radii.top_left_x = 56; g.outer_radii.top_left_y = 10;
    g.inner_radii.top_left_x = 52; g.inner_radii.top_left_y = 6;
    const Ref ref(g);
    require(!ref.doubtful, "radio interior de todo el ancho: se compara");
    const auto spans = paint({g}, false), oracle = paint({g}, true), bytes = ref.frame();
    require(spans == oracle, "radio interior de todo el ancho: tramos = oraculo");
    int worst = 0;
    for (std::size_t k = 0; k < bytes.size(); ++k)
      if (!ref.unsure[k / 4]) worst = std::max(worst, std::abs(int(bytes[k]) - int(oracle[k])));
    require(worst == 0, "radio interior de todo el ancho: la referencia da los mismos bytes");
  }
  // 6e. (octavo paso) rounded_uniform_owner: cuando da un lado (o -1), es el
  // de rounded_border_owner en las 256 muestras del pixel, desplazadas como
  // las pasa el bucle. Grupos al azar con posiciones de 1/8, lados de grosor 0,
  // radios interiores por esquina y elipticos, y desplazamientos fraccionarios.
  {
    namespace k = s::render_kernel;
    std::mt19937 rng6e(20261217);
    std::uniform_real_distribution<double> v(0, 1);
    long uniform_side = 0, uniform_none = 0, mixed = 0, inside_box = 0;
    int mismatches = 0;
    for (int n = 0; n < 120; ++n) {
      const float ox = float(std::floor(v(rng6e) * 120) / 8), oy = float(std::floor(v(rng6e) * 120) / 8);
      const float ow = float(12 + std::floor(v(rng6e) * 600) / 8), oh = float(12 + std::floor(v(rng6e) * 600) / 8);
      double th[4];
      for (double& t : th) t = v(rng6e) < .15 ? 0 : 1 + std::floor(v(rng6e) * 40) / 4;
      if (th[0] + th[2] >= oh - 2) th[0] = th[2] = 2;
      if (th[1] + th[3] >= ow - 2) th[1] = th[3] = 2;
      auto g = group({ox, oy, ow, oh}, th[0], th[1], th[2], th[3]);
      const double iw = g.inner.width, ih = g.inner.height;
      p::Radii& q = g.inner_radii;
      for (float* r : {&q.top_left_x, &q.top_right_x, &q.bottom_right_x, &q.bottom_left_x}) *r = v(rng6e) < .2 ? 0.f : float(v(rng6e) * iw / 2);
      for (float* r : {&q.top_left_y, &q.top_right_y, &q.bottom_right_y, &q.bottom_left_y}) *r = v(rng6e) < .2 ? 0.f : float(v(rng6e) * ih / 2);
      const k::Corners inner = k::corners_of(g.inner_radii);
      const double dx = n % 3 == 0 ? 0 : (n % 7) * .375 - 1.125, dy = n % 3 == 0 ? 0 : 1.25 - (n % 5) * .5;
      for (int y = int(std::floor(oy + dy)) - 1; y <= int(std::ceil(oy + oh + dy)); ++y)
        for (int x = int(std::floor(ox + dx)) - 1; x <= int(std::ceil(ox + ow + dx)); ++x) {
          const k::Rect b{double(x), double(y), double(x) + 1, double(y) + 1};
          const double x0 = b.l + (0 + .5) * (b.r - b.l) / 16, x1 = b.l + (15 + .5) * (b.r - b.l) / 16;
          const double y0 = b.t + (0 + .5) * (b.b - b.t) / 16, y1 = b.t + (15 + .5) * (b.b - b.t) / 16;
          const int u = k::rounded_uniform_owner(g, inner, x0 - dx, x1 - dx, y0 - dy, y1 - dy);
          if (u == -2) { ++mixed; continue; }
          if (u >= 0) ++uniform_side; else ++uniform_none;
          const double il = g.inner.x, it = g.inner.y, ir = il + g.inner.width, ib = it + g.inner.height;
          if (u >= 0 && x0 - dx > il && x1 - dx < ir && y0 - dy > it && y1 - dy < ib) ++inside_box;
          for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx) {
            const double px = b.l + (sx + .5) * (b.r - b.l) / 16, py = b.t + (sy + .5) * (b.b - b.t) / 16;
            if (k::rounded_border_owner(g, inner, px - dx, py - dy) != u && mismatches++ < 5)
              std::fprintf(stderr, "FAIL lado uniforme grupo %d pixel %d,%d muestra %d,%d: %d\n", n, x, y, sx, sy, u);
          }
        }
    }
    require(mismatches == 0, "rounded_uniform_owner = rounded_border_owner en las 256 muestras");
    require(uniform_side > 10000 && uniform_none > 1000 && mixed > 1000 && inside_box > 1000, "hay pixeles de un lado (tambien en las cajas de esquina), sin lado y mixtos");
    std::printf("lado uniforme con radios: %ld pixeles de un lado (%ld en cajas de esquina), %ld sin lado, %ld mixtos\n",
                uniform_side, inside_box, uniform_none, mixed);
  }
  // 6f. (noveno paso) inset_block y shade_rounded_block: cuando dan una
  // respuesta, es la de inside_inset y shade_rounded en las 256 muestras del
  // pixel. Grupos al azar en octavos con radios exteriores por esquina y
  // elipticos (algunos 0), grosores 0 a 15 por cuartos, doble, groove y ridge.
  {
    namespace bm = s::border_math;
    std::mt19937 rng6f(20261218);
    std::uniform_real_distribution<double> v(0, 1);
    long known = 0, unknown = 0, inside = 0, outside = 0, mixed_inset = 0;
    int mismatches = 0;
    const int layered_styles[] = {AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_RIDGE};
    for (int n = 0; n < 150; ++n) {
      const float ox = float(std::floor(v(rng6f) * 80) / 8), oy = float(std::floor(v(rng6f) * 80) / 8);
      const float ow = float(20 + std::floor(v(rng6f) * 600) / 8), oh = float(20 + std::floor(v(rng6f) * 600) / 8);
      double th[4];
      for (double& t : th) t = v(rng6f) < .1 ? 0 : 1 + std::floor(v(rng6f) * 56) / 4;
      if (th[0] + th[2] >= oh - 2) th[0] = th[2] = 3;
      if (th[1] + th[3] >= ow - 2) th[1] = th[3] = 3;
      auto g = group({ox, oy, ow, oh}, th[0], th[1], th[2], th[3]);
      p::Radii& o = g.outer_radii;
      for (float* r : {&o.top_left_x, &o.top_right_x, &o.bottom_right_x, &o.bottom_left_x}) *r = v(rng6f) < .15 ? 0.f : float(v(rng6f) * ow / 2);
      for (float* r : {&o.top_left_y, &o.top_right_y, &o.bottom_right_y, &o.bottom_left_y}) *r = v(rng6f) < .15 ? 0.f : float(v(rng6f) * oh / 2);
      for (auto& side : g.sides) side = {true, layered_styles[int(v(rng6f) * 3) % 3], p::Color{.8f, .3f, .2f, 1}};
      const auto half = [&](int k) { return bm::thickness(g, k) / 2; };
      for (int y = int(std::floor(oy)) - 1; y <= int(std::ceil(oy + oh)); ++y)
        for (int x = int(std::floor(ox)) - 1; x <= int(std::ceil(ox + ow)); ++x) {
          const double x0 = x + (0 + .5) / 16, x1 = x + (15 + .5) / 16, y0 = y + (0 + .5) / 16, y1 = y + (15 + .5) / 16;
          const int r = bm::inset_block(g, half, x0, x1, y0, y1);
          if (r < 0) ++mixed_inset; else (r ? inside : outside)++;
          double f[4];
          for (int k = 0; k < 4; ++k) { f[k] = bm::shade_rounded_block(g, k, x0, x1, y0, y1); (f[k] >= 0 ? known : unknown)++; }
          for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx) {
            const double px = x + (sx + .5) / 16, py = y + (sy + .5) / 16;
            if (r >= 0 && bm::inside_inset(g, half, px, py) != (r == 1) && mismatches++ < 5)
              std::fprintf(stderr, "FAIL inset_block grupo %d pixel %d,%d muestra %d,%d: %d\n", n, x, y, sx, sy, r);
            for (int k = 0; k < 4; ++k)
              if (f[k] >= 0 && bm::shade_rounded(g, k, px, py) != f[k] && mismatches++ < 5)
                std::fprintf(stderr, "FAIL tono comun grupo %d lado %d pixel %d,%d muestra %d,%d: %g\n", n, k, x, y, sx, sy, f[k]);
          }
        }
    }
    require(mismatches == 0, "inset_block y shade_rounded_block = inside_inset y shade_rounded en las 256 muestras");
    require(inside > 10000 && outside > 10000 && mixed_inset > 1000 && known > 10000 && unknown > 1000, "hay pixeles dentro, fuera, mixtos, de tono comun y sin el");
    std::printf("tono comun con radios: %ld dentro, %ld fuera, %ld mixtos; %ld tonos comunes, %ld por muestra\n", inside, outside, mixed_inset, known, unknown);
  }
  // 6g. (decimo paso) corner_dot_sums: en los pixeles de caja de esquina cuyo
  // lado comun es punteado (bits de tono box_dotted de corner_box), la suma es
  // la del bucle de muestras con cobertura y rounded_dot::paints, bit a bit.
  // Grupos al azar en octavos con radios exteriores por esquina y elipticos,
  // lados punteados (algunos ausentes o de grosor 0) y desplazamientos
  // fraccionarios.
  {
    namespace k = s::render_kernel;
    std::mt19937 rng6g(20261219);
    std::uniform_real_distribution<double> v(0, 1);
    long dotted_boxes = 0, none = 0, whole = 0, single = 0, several = 0, groups6g = 0, ties = 0;
    int mismatches = 0;
    for (int n = 0; n < 160; ++n) {
      const bool tie_group = n % 4 == 3;
      float ox = float(std::floor(v(rng6g) * 80) / 8), oy = float(std::floor(v(rng6g) * 80) / 8);
      float ow = float(30 + std::floor(v(rng6g) * 600) / 8), oh = float(30 + std::floor(v(rng6g) * 600) / 8);
      if (tie_group) {
        ox = float(std::floor(v(rng6g) * 10) + (1 + 2 * std::floor(v(rng6g) * 16)) / 32);
        oy = float(std::floor(v(rng6g) * 10) + (1 + 2 * std::floor(v(rng6g) * 16)) / 32);
        ow = float(2.5 + 5 * (6 + std::floor(v(rng6g) * 30))); oh = float(2.5 + 5 * (6 + std::floor(v(rng6g) * 22)));
      }
      double th[4];
      for (double& t : th) t = v(rng6g) < .08 ? 0 : 1 + std::floor(v(rng6g) * 40) / 4;
      // Un grupo de cada cuatro busca empates exactos con el borde del disco:
      // grosor 2,5 (radio 1,25, el triangulo 0,75-1-1,25), caja en 1/32 impares
      // con lados de 2,5 + 5 m y radios exteriores menores que medio grosor:
      // la linea media de la esquina no es curva, el paso entre centros es 5 y
      // los centros y las muestras caen en la misma rejilla.
      if (tie_group) for (double& t : th) t = 2.5;
      if (th[0] + th[2] >= oh - 2) th[0] = th[2] = 3;
      if (th[1] + th[3] >= ow - 2) th[1] = th[3] = 3;
      auto g = group({ox, oy, ow, oh}, th[0], th[1], th[2], th[3]);
      for (auto& side : g.sides) side = {v(rng6g) > .05, AETHER_BORDER_STYLE_DOTTED, p::Color{.2f, .6f, .9f, .8f}};
      float rx[4], ry[4];
      for (int c = 0; c < 4; ++c) {
        const double pick = v(rng6g);
        rx[c] = pick < .12 ? 0.f : float(v(rng6g) * ow * .49);
        ry[c] = pick < .12 ? 0.f : pick < .5 ? std::min(rx[c], float(oh * .49)) : float(v(rng6g) * oh * .49);
      }
      if (rx[n % 4] == 0) { rx[n % 4] = float(ow * .3); ry[n % 4] = float(oh * .25); }
      if (tie_group) for (int c = 0; c < 4; ++c) rx[c] = ry[c] = .5f;
      auto& o = g.outer_radii;
      o.top_left_x = rx[0]; o.top_left_y = ry[0]; o.top_right_x = rx[1]; o.top_right_y = ry[1];
      o.bottom_right_x = rx[2]; o.bottom_right_y = ry[2]; o.bottom_left_x = rx[3]; o.bottom_left_y = ry[3];
      const auto less = [](float r, double w) { return float(std::max(0.0, double(r) - w)); };
      auto& q = g.inner_radii;
      q.top_left_x = less(rx[0], th[3]); q.top_left_y = less(ry[0], th[0]); q.top_right_x = less(rx[1], th[1]); q.top_right_y = less(ry[1], th[0]);
      q.bottom_right_x = less(rx[2], th[1]); q.bottom_right_y = less(ry[2], th[2]); q.bottom_left_x = less(rx[3], th[3]); q.bottom_left_y = less(ry[3], th[2]);
      s::rounded_dot::Dots dots;
      if (s::rounded_dot::make(g, 4096, dots) != s::rounded_dot::Build::ok) continue;
      ++groups6g;
      const k::Corners outer = k::corners_of(g.outer_radii), inner = k::corners_of(g.inner_radii);
      const double dx = n % 3 == 0 || tie_group ? 0 : (n % 7) * .375 - 1.125, dy = n % 3 == 0 || tie_group ? 0 : 1.25 - (n % 5) * .5;
      const k::Rect original{ox + dx, oy + dy, ox + ow + dx, oy + oh + dy};
      const k::Rect inner_original{g.inner.x + dx, g.inner.y + dy, double(g.inner.x) + g.inner.width + dx, double(g.inner.y) + g.inner.height + dy};
      for (int y = int(std::floor(oy + dy)) - 1; y <= int(std::ceil(oy + oh + dy)); ++y)
        for (int x = int(std::floor(ox + dx)) - 1; x <= int(std::ceil(ox + ow + dx)); ++x) {
          const k::Rect b{double(x), double(y), double(x) + 1, double(y) + 1};
          const double x0 = b.l + (0 + .5) * (b.r - b.l) / 16, x1 = b.l + (15 + .5) * (b.r - b.l) / 16;
          const double y0 = b.t + (0 + .5) * (b.b - b.t) / 16, y1 = b.t + (15 + .5) * (b.b - b.t) / 16;
          const int box = k::corner_box(g, original, inner_original, outer, inner, x0, x1, y0, y1, dx, dy);
          if (box == k::box_no_side || (box >> k::box_shade_shift) != k::box_dotted) continue;
          ++dotted_boxes;
          const int side = (box & 7) - 2;
          const int blk = s::rounded_dot::block(dots, g, side, x0 - dx, x1 - dx, y0 - dy, y1 - dy);
          double cx = 0, cy = 0;
          if (blk == 0) ++none; else if (blk == 256) ++whole;
          else if (s::rounded_dot::only(dots, side, side % 2 == 0 ? x0 - dx : y0 - dy, side % 2 == 0 ? x1 - dx : y1 - dy, cx, cy) == 1) {
            ++single;
            const double r2 = dots.sides[std::size_t(side)].r2;
            for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx) {
              const double ex = (b.l + (sx + .5) * (b.r - b.l) / 16 - dx) - cx, ey = (b.t + (sy + .5) * (b.b - b.t) / 16 - dy) - cy;
              if (ex * ex + ey * ey == r2) ++ties;
            }
          } else ++several;
          double fast[4]{}, slow[4]{};
          k::corner_dot_sums(b, original, outer, inner_original, inner, box, dots, g, side, dx, dy, fast);
          const auto& sd = g.sides[std::size_t(side)];
          const double a = sd.color.a;
          for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx) {
            const double px = b.l + (sx + .5) * (b.r - b.l) / 16, py = b.t + (sy + .5) * (b.b - b.t) / 16;
            if (!k::corner_inside(original, outer, px, py)) continue;
            if (k::contains(inner_original, 0, px, py) && k::corner_inside(inner_original, inner, px, py)) continue;
            if (k::rounded_border_owner(g, inner, px - dx, py - dy) != side) continue;
            if (!s::rounded_dot::paints(dots, g, side, px - dx, py - dy)) continue;
            slow[0] += std::clamp(double(sd.color.b) * 1.0, 0.0, 1.0) * a; slow[1] += std::clamp(double(sd.color.g) * 1.0, 0.0, 1.0) * a;
            slow[2] += std::clamp(double(sd.color.r) * 1.0, 0.0, 1.0) * a; slow[3] += a;
          }
          if (std::memcmp(fast, slow, sizeof fast) != 0 && mismatches++ < 5)
            std::fprintf(stderr, "FAIL discos por pixel grupo %d pixel %d,%d lado %d: %.17g frente a %.17g\n", n, x, y, side, fast[3], slow[3]);
        }
    }
    require(mismatches == 0, "corner_dot_sums = bucle de muestras con paints, bit a bit");
    require(groups6g > 120 && none > 1000 && whole > 1000 && single > 1000 && several > 100 && ties > 1000, "hay pixeles sin disco, de un disco entero, de un disco (con muestras en el borde exacto) y de varios");
    std::printf("discos por pixel con radios: %ld grupos, %ld pixeles de caja de esquina punteados: %ld sin disco, %ld enteros, %ld de un disco (%ld muestras en el borde exacto), %ld de varios\n",
                groups6g, dotted_boxes, none, whole, single, ties, several);
  }
  if (failures) return 1;
  std::printf("estilos de borde: %d grupos al azar (%llu pixeles, %llu pintados), tramos = oraculo = referencia; %llu pixeles de banda resueltos sin muestrear (punteado: %llu de %llu); con radios: %d grupos al azar (%llu pixeles pintados), tramos = oraculo = referencia; doble, groove, ridge, inset, outset, punteado y umbrales comprobados; punteado con radios: %d grupos al azar (%d sin comparar), %llu pixeles pintados, %llu pixeles dudosos de %llu, %llu pixeles de banda resueltos sin muestrear (%llu cerca de un umbral), %d grupos trasladados iguales a su referencia movida; juntas por contornos intermedios iguales en %d esquinas rectas de grosores distintos; punteado fino con radios: %d grupos, %d pixeles de banda con dos discos\n",
              groups, (unsigned long long)pixels, (unsigned long long)painted_pixels, (unsigned long long)band_total,
              (unsigned long long)dotted_resolved, (unsigned long long)dotted_band, rounded_groups, (unsigned long long)rounded_painted,
              dotted_groups, dotted_skipped, (unsigned long long)dotted_painted, (unsigned long long)dotted_unsure, (unsigned long long)(dotted_unsure + dotted_compared),
              (unsigned long long)dotted_band_total, (unsigned long long)dotted_band_unsure, dotted_moved, uneven_joins, two_disk_groups, two_disk_pixels);
  return 0;
}
