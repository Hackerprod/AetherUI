// Render propio, T4.7 segundo paso: sombras rectangulares bajo un recorte
// redondeado (un panel con radios y overflow oculto que contiene una tarjeta con
// sombra). Esta prueba fija, en escenas al azar con recortes de radio uniforme,
// por esquina, elipticos y anidados:
//  1. que cada pixel es la sombra recortada definida aqui: la suma, sobre las
//     256 celdas de 1/16 de pixel cuyo centro esta dentro de todos los
//     recortes, de la integral exacta de la sombra en la celda (forma cerrada
//     con erf, escrita aparte), menos la parte bajo la caja; como mucho un
//     nivel de diferencia por canal;
//  2. que fuera de las cajas de esquina de los recortes cada pixel es el mismo
//     byte a byte que con un recorte rectangular igual: el recorte redondeado
//     no cambia la sombra donde no recorta;
//  3. que el rasterizado por tramos y el oraculo dan los mismos bytes y el
//     mismo trabajo;
//  4. el cobro: shadow_clip_pixels son los pixeles que tocan alguna caja de
//     esquina de algun recorte, y shadow_clip_lines las columnas y filas que
//     tienen alguno, contados aqui pixel a pixel.
// Segunda parte, sombras con radio (T4.7, tercer paso): caja con radios
// uniformes, por esquina o elipticos. Fuera del tramo central del recorte cada
// pixel es la suma, sobre las 16x16 subceldas del pixel recortado al dibujo con
// centro dentro de todos los recortes y fuera de la caja B (con sus radios), de
// la integral de la figura S (con los radios que da la extension segun CSS)
// convolucionada con la gaussiana. Aqui esa integral se escribe de otra forma
// que en rounded_shadow.h: por cada altura q de S, el tramo [L(q),R(q)] de la
// fila en forma cerrada en x, y en q Gauss-Legendre por trozos solo donde una
// esquina de S cambia el tramo (con cambio de variable en los extremos del arco
// para quitar la raiz), forma cerrada donde no. Sin desenfoque, las subceldas
// con centro tambien dentro de S. Se comparan uno de cada tres pixeles de
// esquina; el resto de pixeles, igual que con recortes rectangulares, y que el
// cobro cubre cada pixel de esquina: sus cuatro vertices en cada curva cuyas
// cajas de esquina toca (shadow_clip_tests) y, si suma subceldas, sus centros en
// cada curva (clip_corner_samples) y sus subceldas (corner_samples). Con
// desenfoque, el pixel entero dentro de los recortes que no toca B va por el
// camino de siempre. Las evaluaciones de Phi y Psi cobradas son las hechas.
// AETHER_SHADOW_CLIP_PPM=ruta escribe la escena de muestra para mirarla.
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
void require(bool ok, const char* what, int t = -1) {
  if (!ok) { std::fprintf(stderr, "FAIL caso %d: %s\n", t, what); ++failures; }
}
constexpr int W = 160, H = 120;

struct Clip { double l, t, r, b; double rx[4], ry[4]; };
struct Scene {
  std::vector<Clip> clips;
  double bl, bt, bw, bh, ox, oy, spread, blur;
  float color[4];
  double brx[4]{}, bry[4]{};  // radios de la caja (segunda parte)
};

// Pertenencia escrita aqui: dentro del rectangulo y, en cada esquina con radios,
// dentro de su elipse.
bool inside(const Clip& c, double x, double y) {
  if (x < c.l || x > c.r || y < c.t || y > c.b) return false;
  const double cx[4] = {c.l + c.rx[0], c.r - c.rx[1], c.r - c.rx[2], c.l + c.rx[3]};
  const double cy[4] = {c.t + c.ry[0], c.t + c.ry[1], c.b - c.ry[2], c.b - c.ry[3]};
  for (int k = 0; k < 4; ++k) {
    if (c.rx[k] <= 0 || c.ry[k] <= 0) continue;
    const bool left = k == 0 || k == 3, top = k < 2;
    if ((left ? x < cx[k] : x > cx[k]) && (top ? y < cy[k] : y > cy[k])) {
      const double u = (x - cx[k]) / c.rx[k], v = (y - cy[k]) / c.ry[k];
      if (u * u + v * v > 1 + 1e-12) return false;
    }
  }
  return true;
}
// Pixel entero que toca alguna caja de esquina abierta del recorte (la caja
// [rx x ry] pegada a su vertice; con radio 0 es vacia, y solo cuenta el pixel
// que sobresale del rectangulo por una esquina fraccionaria).
bool touches_corner(const Clip& c, int x, int y) {
  const double X = x, Y = y;
  return (X < c.l + c.rx[0] && Y < c.t + c.ry[0]) || (X + 1 > c.r - c.rx[1] && Y < c.t + c.ry[1]) ||
         (X + 1 > c.r - c.rx[2] && Y + 1 > c.b - c.ry[2]) || (X < c.l + c.rx[3] && Y + 1 > c.b - c.ry[3]);
}
// Integral de Phi((x-a)/s)-Phi((x-b)/s) en [lo,hi], en forma cerrada:
// G(t) = t*Phi(t/s) + s*phi(t/s) es una primitiva de Phi(t/s).
double G(double t, double sg) {
  const double z = t / sg;
  return t * 0.5 * std::erfc(-z / std::sqrt(2.0)) + sg * std::exp(-z * z / 2) / std::sqrt(2 * 3.14159265358979323846);
}
double band(double lo, double hi, double a, double b, double sg) {
  if (!(hi > lo) || !(b > a)) return 0;
  if (sg == 0) return std::max(0.0, std::min(hi, b) - std::max(lo, a));
  return (G(hi - a, sg) - G(lo - a, sg)) - (G(hi - b, sg) - G(lo - b, sg));
}

std::vector<p::Command> commands(const Scene& sc, bool round) {
  std::vector<p::Command> c{p::Fill{{0, 0, float(W), float(H)}, {}, {1, 1, 1, 1}}};
  for (const auto& k : sc.clips) {
    aether_corner_radii r{};
    if (round) r = {float(k.rx[0]), float(k.ry[0]), float(k.rx[1]), float(k.ry[1]), float(k.rx[2]), float(k.ry[2]), float(k.rx[3]), float(k.ry[3])};
    c.push_back(p::PushClip{{float(k.l), float(k.t), float(k.r - k.l), float(k.b - k.t)}, r});
  }
  const aether_corner_radii br{float(sc.brx[0]), float(sc.bry[0]), float(sc.brx[1]), float(sc.bry[1]),
                               float(sc.brx[2]), float(sc.bry[2]), float(sc.brx[3]), float(sc.bry[3])};
  c.push_back(p::BoxShadow{{float(sc.bl), float(sc.bt), float(sc.bw), float(sc.bh)}, br,
                           aether_shadow{float(sc.ox), float(sc.oy), float(sc.blur), float(sc.spread),
                                         {sc.color[0], sc.color[1], sc.color[2], sc.color[3]}, 0}});
  for (std::size_t i = 0; i < sc.clips.size(); ++i) c.push_back(p::PopClip{});
  return c;
}

struct Out { std::vector<std::uint8_t> pixels; std::uint64_t work{}, clip_pixels{}, clip_lines{}, clip_samples{}, corner_samples{}, evaluations{}, charged_evaluations{}, clip_tests{}; s::Status status{}; resolved::Refusal refused{}; };
Out paint(std::vector<p::Command> cmds, bool reference) {
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  auto prepared = p::prepare(p::Snapshot{std::move(cmds)});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { std::fprintf(stderr, "FAIL prepare\n"); std::exit(1); }
  aether::rendering::software::rounded_shadow::rs_calls = 0;
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  Out out; out.status = r.status; out.refused = r.refused; out.work = r.pixel_budget;
  out.evaluations = aether::rendering::software::rounded_shadow::rs_calls;
  out.charged_evaluations = r.cost[s::CostKind::shadow_corner_evaluations];
  out.clip_pixels = r.cost[s::CostKind::shadow_clip_pixels]; out.clip_lines = r.cost[s::CostKind::shadow_clip_lines];
  out.clip_samples = r.cost[s::CostKind::clip_corner_samples]; out.corner_samples = r.cost[s::CostKind::corner_samples];
  out.clip_tests = r.cost[s::CostKind::shadow_clip_tests];
  if (r.status != s::Status::ok) return out;
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
  out.pixels.assign(view.begin(), view.end());
  return out;
}

Clip random_clip(std::mt19937& rng, double l0, double t0, double r0, double b0, int kind) {
  std::uniform_real_distribution<double> U(0, 1);
  auto q = [](double v) { return std::round(v * 4) / 4; };
  Clip c{};
  c.l = q(l0 + U(rng) * 20); c.t = q(t0 + U(rng) * 15);
  c.r = q(r0 - U(rng) * 20); c.b = q(b0 - U(rng) * 15);
  const double w = c.r - c.l, h = c.b - c.t;
  if (kind == 0) {  // radio uniforme
    const double r = q(2 + U(rng) * (std::min(w, h) / 2 - 2));
    for (int k = 0; k < 4; ++k) c.rx[k] = c.ry[k] = r;
  } else {          // por esquina o elipticos; caben (suma por lado <= lado)
    for (int k = 0; k < 4; ++k) {
      c.rx[k] = U(rng) < .15 ? 0 : q(U(rng) * w / 2);
      c.ry[k] = kind == 1 ? c.rx[k] : (U(rng) < .15 ? 0 : q(U(rng) * h / 2));
      if (c.rx[k] == 0 || c.ry[k] == 0) c.rx[k] = c.ry[k] = 0;
      c.ry[k] = std::min(c.ry[k], h / 2); c.rx[k] = std::min(c.rx[k], w / 2);
    }
  }
  return c;
}
Scene random_scene(std::mt19937& rng) {
  std::uniform_real_distribution<double> U(0, 1);
  auto q = [](double v) { return std::round(v * 4) / 4; };
  Scene sc{};
  sc.clips.push_back(random_clip(rng, 2, 2, W - 2, H - 2, int(U(rng) * 3)));
  if (U(rng) < .35) {
    const auto& o = sc.clips.back();
    sc.clips.push_back(random_clip(rng, o.l - 10, o.t - 8, o.r + 10, o.b + 8, int(U(rng) * 3)));
  }
  const auto& c = sc.clips.front();
  sc.bl = q(c.l - 15 + U(rng) * 40); sc.bt = q(c.t - 12 + U(rng) * 30);
  sc.bw = q(20 + U(rng) * 90); sc.bh = q(15 + U(rng) * 60);
  sc.ox = q(-10 + U(rng) * 20); sc.oy = q(-8 + U(rng) * 16);
  sc.spread = q(-4 + U(rng) * 10);
  sc.blur = U(rng) < .15 ? 0 : q(1 + U(rng) * 30);
  sc.color[0] = float(U(rng)); sc.color[1] = float(U(rng)); sc.color[2] = float(U(rng)); sc.color[3] = float(.3 + U(rng) * .7);
  return sc;
}
unsigned byte_of(double v) { return unsigned(std::floor(v * 255 + .5)); }

// ---- Segunda parte: figura con radios ---------------------------------------
struct RR { double l, t, r, b, rx[4], ry[4]; };
bool in_rr(const RR& o, double x, double y) {
  Clip c{o.l, o.t, o.r, o.b, {o.rx[0], o.rx[1], o.rx[2], o.rx[3]}, {o.ry[0], o.ry[1], o.ry[2], o.ry[3]}};
  return inside(c, x, y);
}
// Regla de CSS (Backgrounds 3, 7.1.1) para el radio de una sombra exterior
// con extension e, escrita desde la especificacion.
double css_spread(double r, double e) {
  if (r <= 0) return 0;
  if (e >= 0) { const double q = r / e; return q < 1 && e > 0 ? r + e * (1 + (q - 1) * (q - 1) * (q - 1)) : r + e; }
  return std::max(0.0, r + e);
}
RR figure_of(const Scene& sc) {
  RR s{sc.bl - sc.spread + sc.ox, sc.bt - sc.spread + sc.oy, sc.bl + sc.bw + sc.spread + sc.ox, sc.bt + sc.bh + sc.spread + sc.oy, {}, {}};
  for (int k = 0; k < 4; ++k) {
    s.rx[k] = css_spread(sc.brx[k], sc.spread); s.ry[k] = css_spread(sc.bry[k], sc.spread);
    if (s.rx[k] <= 0 || s.ry[k] <= 0) s.rx[k] = s.ry[k] = 0;
  }
  const double w = s.r - s.l, h = s.b - s.t;
  double f = 1;
  auto fit = [&](double side, double a, double b) { if (a + b > side && a + b > 0) f = std::min(f, side / (a + b)); };
  fit(w, s.rx[0], s.rx[1]); fit(w, s.rx[3], s.rx[2]); fit(h, s.ry[0], s.ry[3]); fit(h, s.ry[1], s.ry[2]);
  for (int k = 0; k < 4; ++k) { s.rx[k] *= f; s.ry[k] *= f; }
  return s;
}
// Tramo de S a la altura q (S es convexa).
void row_of(const RR& s, double q, double& L, double& R) {
  L = s.l; R = s.r;
  const auto arc = [](double d, double rx, double ry) { const double u = d / ry; return rx * std::sqrt(std::max(0.0, 1 - u * u)); };
  if (s.rx[0] > 0 && q < s.t + s.ry[0]) L = std::max(L, s.l + s.rx[0] - arc(s.t + s.ry[0] - q, s.rx[0], s.ry[0]));
  if (s.rx[3] > 0 && q > s.b - s.ry[3]) L = std::max(L, s.l + s.rx[3] - arc(q - (s.b - s.ry[3]), s.rx[3], s.ry[3]));
  if (s.rx[1] > 0 && q < s.t + s.ry[1]) R = std::min(R, s.r - s.rx[1] + arc(s.t + s.ry[1] - q, s.rx[1], s.ry[1]));
  if (s.rx[2] > 0 && q > s.b - s.ry[2]) R = std::min(R, s.r - s.rx[2] + arc(q - (s.b - s.ry[2]), s.rx[2], s.ry[2]));
}
double Phi(double z) { return 0.5 * std::erfc(-z / std::sqrt(2.0)); }
// Integral en [u,v] de Phi((c-q)/s) en q: G(c-u)-G(c-v).
double phi_int(double c, double u, double v, double sg) { return G(c - u, sg) - G(c - v, sg); }
// Nodos de Gauss-Legendre de 12 puntos en [-1,1].
const double GLX[6] = {0.1252334085114689, 0.3678314989981802, 0.5873179542866175, 0.7699026741943047, 0.9041172563704749, 0.9815606342467192};
const double GLW[6] = {0.2491470458134028, 0.2334925365383548, 0.2031674267230659, 0.1600783285433462, 0.1069393259953184, 0.0471753363865118};
// Integral de la figura convolucionada sobre [xa,xb] x [y0,y1] (sigma > 0).
double figure_integral(const RR& s, double xa, double xb, double y0, double y1, double sg) {
  if (!(xb > xa) || !(y1 > y0)) return 0;
  const auto across = [&](double L, double R) {  // integral en x de [L,R] convolucionado sobre [xa,xb]
    return R > L ? band(xa, xb, L, R, sg) : 0.0;
  };
  const auto by = [&](double q) { return Phi((y1 - q) / sg) - Phi((y0 - q) / sg); };
  const double lo = std::max(s.t, y0 - 7 * sg), hi = std::min(s.b, y1 + 7 * sg);
  if (!(hi > lo)) return 0;
  std::vector<double> cut{lo, hi};
  for (double c : {s.t + s.ry[0], s.t + s.ry[1], s.b - s.ry[2], s.b - s.ry[3], y0, y1}) if (c > lo && c < hi) cut.push_back(c);
  std::sort(cut.begin(), cut.end());
  const double top = std::max(s.ry[0], s.ry[1]), bottom = std::max(s.ry[2], s.ry[3]);
  double total = 0;
  for (std::size_t i = 0; i + 1 < cut.size(); ++i) {
    const double u = cut[i], v = cut[i + 1];
    if (!(v > u)) continue;
    const double mid = (u + v) / 2;
    if (mid >= s.t + top && mid <= s.b - bottom) {  // tramo recto: [l,r] fijo, forma cerrada en q
      total += across(s.l, s.r) * (phi_int(y1, u, v, sg) - phi_int(y0, u, v, sg));
      continue;
    }
    // Arco: trozos de longitud sigma; el primero desde s.t y el ultimo hasta s.b
    // con q = extremo + d*t^2 (quita la raiz del arco).
    const int n = std::max(1, int(std::ceil((v - u) / std::max(sg, 1.0 / 16))));
    for (int k = 0; k < n; ++k) {
      const double a = u + (v - u) * k / n, b = u + (v - u) * (k + 1) / n;
      const bool from_top = a == s.t, to_bottom = b == s.b;
      for (int g = 0; g < 12; ++g) {
        const double x = g < 6 ? -GLX[g] : GLX[g - 6], w = g < 6 ? GLW[g] : GLW[g - 6];
        const double tt = (x + 1) / 2;
        double q, jac;
        if (from_top) { q = a + (b - a) * tt * tt; jac = 2 * (b - a) * tt; }
        else if (to_bottom) { q = b - (b - a) * tt * tt; jac = 2 * (b - a) * tt; }
        else { q = a + (b - a) * tt; jac = b - a; }
        double L, R; row_of(s, q, L, R);
        total += w / 2 * jac * by(q) * across(L, R);
      }
    }
  }
  return total;
}
unsigned mul(unsigned a, unsigned b) { return (a * b + 127) / 255; }
}  // namespace

int main() {
  std::mt19937 rng(11);
  int scenes = 0, nested = 0, elliptic = 0;
  std::uint64_t compared = 0, clipped_pixels = 0, off_by_one = 0;
  for (int t = 0; t < 160; ++t) {
    const Scene sc = random_scene(rng);
    const auto spans = paint(commands(sc, true), false);
    const auto oracle = paint(commands(sc, true), true);
    const auto flat = paint(commands(sc, false), false);
    require(spans.status == s::Status::ok && spans.refused == resolved::Refusal::none, "la sombra bajo recorte redondeado se pinta", t);
    require(oracle.status == s::Status::ok, "el oraculo la pinta", t);
    require(flat.status == s::Status::ok, "con recorte rectangular se pinta", t);
    if (spans.status != s::Status::ok || oracle.status != s::Status::ok || flat.status != s::Status::ok) continue;
    ++scenes; if (sc.clips.size() > 1) ++nested;
    for (const auto& k : sc.clips) if (k.rx[0] != k.ry[0] || k.rx[0] != k.rx[1] || k.rx[1] != k.rx[2] || k.rx[2] != k.rx[3]) { ++elliptic; break; }
    // 3. Tramos = oraculo, bytes y trabajo.
    require(spans.pixels == oracle.pixels, "tramos = oraculo byte a byte", t);
    require(spans.work == oracle.work && spans.clip_pixels == oracle.clip_pixels && spans.clip_lines == oracle.clip_lines, "tramos = oraculo en trabajo", t);
    // Geometria: la sombra, su soporte y el rectangulo pintado.
    const double sg = sc.blur / 2;
    const double sl = sc.bl - sc.spread + sc.ox, st = sc.bt - sc.spread + sc.oy, sr = sc.bl + sc.bw + sc.spread + sc.ox, sb = sc.bt + sc.bh + sc.spread + sc.oy;
    double rl = std::max(0.0, sl - 4 * sg), rt = std::max(0.0, st - 4 * sg), rr = std::min(double(W), sr + 4 * sg), rb = std::min(double(H), sb + 4 * sg);
    for (const auto& k : sc.clips) { rl = std::max(rl, k.l); rt = std::max(rt, k.t); rr = std::min(rr, k.r); rb = std::min(rb, k.b); }
    const bool drawn = sr > sl && sb > st && rr > rl && rb > rt;
    // 4. Cobro, pixel a pixel.
    std::uint64_t expect_pixels = 0, expect_lines = 0;
    std::vector<char> column(W, 0), row(H, 0);
    std::vector<char> corner(std::size_t(W) * H, 0);
    if (drawn) {
      for (int y = int(std::floor(rt)); y < int(std::ceil(rb)); ++y)
        for (int x = int(std::floor(rl)); x < int(std::ceil(rr)); ++x) {
          bool hit = false;
          for (const auto& k : sc.clips) hit = hit || touches_corner(k, x, y);
          if (!hit) continue;
          corner[std::size_t(y) * W + x] = 1; ++expect_pixels; column[x] = 1; row[y] = 1;
        }
      for (char v : column) expect_lines += v;
      for (char v : row) expect_lines += v;
    }
    require(spans.clip_pixels == expect_pixels, "shadow_clip_pixels = pixeles que tocan una caja de esquina, contados aqui", t);
    require(spans.clip_lines == expect_lines, "shadow_clip_lines = columnas y filas con alguno, contadas aqui", t);
    clipped_pixels += expect_pixels;
    // 1 y 2. Cada pixel.
    const unsigned alpha = byte_of(sc.color[3]);
    const unsigned ch[3] = {byte_of(sc.color[2]), byte_of(sc.color[1]), byte_of(sc.color[0])};
    int far = 0;
    for (int y = 0; y < H; ++y)
      for (int x = 0; x < W; ++x) {
        const std::uint8_t* got = spans.pixels.data() + (std::size_t(y) * W + x) * 4;
        const std::uint8_t* plain = flat.pixels.data() + (std::size_t(y) * W + x) * 4;
        if (!corner[std::size_t(y) * W + x]) {
          if (!std::equal(got, got + 4, plain)) { require(false, "fuera de las esquinas, igual que con recorte rectangular", t); goto next; }
          continue;
        }
        // Celdas de 1/16 dentro de todos los recortes.
        double cover = 0;
        for (int j = 0; j < 16; ++j) {
          const double lo = std::max(y + j / 16.0, rt), hi = std::min(y + (j + 1) / 16.0, rb);
          const double iy = band(lo, hi, st, sb, sg), ey = band(std::max(lo, sc.bt), std::min(hi, sc.bt + sc.bh), st, sb, sg);
          for (int i = 0; i < 16; ++i) {
            const double px = x + (i + .5) / 16, py = y + (j + .5) / 16;
            bool in = true;
            for (const auto& k : sc.clips) in = in && inside(k, px, py);
            if (!in) continue;
            const double xl = std::max(x + i / 16.0, rl), xh = std::min(x + (i + 1) / 16.0, rr);
            cover += band(xl, xh, sl, sr, sg) * iy - band(std::max(xl, sc.bl), std::min(xh, sc.bl + sc.bw), sl, sr, sg) * ey;
          }
        }
        cover = std::clamp(cover, 0.0, 1.0);
        const unsigned u = unsigned(cover * 255 + .5), sa = mul(alpha, u), inv = 255 - sa;
        std::uint8_t want[4];
        for (int c = 0; c < 3; ++c) want[c] = std::uint8_t(mul(ch[c], sa) + mul(255, inv));
        want[3] = std::uint8_t(sa + mul(255, inv));
        ++compared;
        int worst = 0;
        for (int c = 0; c < 4; ++c) worst = std::max(worst, std::abs(int(got[c]) - int(want[c])));
        if (worst == 1) ++off_by_one;
        if (worst > 1) ++far;
      }
    require(far == 0, "cada pixel de esquina es la sombra recortada escrita aqui (a un nivel)", t);
  next:;
    if (t == 0) if (const char* path = std::getenv("AETHER_SHADOW_CLIP_PPM")) {
      if (FILE* f = std::fopen(path, "wb")) {
        std::fprintf(f, "P6\n%d %d\n255\n", W, H);
        for (std::size_t i = 0; i < spans.pixels.size(); i += 4) { const std::uint8_t rgb[3] = {spans.pixels[i + 2], spans.pixels[i + 1], spans.pixels[i]}; std::fwrite(rgb, 1, 3, f); }
        std::fclose(f);
      }
    }
  }
  // ---- Segunda parte: sombras con radio --------------------------------------
  std::mt19937 rng2(13);
  int round_scenes = 0, round_nested = 0, round_elliptic_box = 0, round_sharp = 0;
  std::uint64_t round_compared = 0, round_off = 0, round_corner = 0, round_cut = 0;
  for (int t = 0; t < 64; ++t) {
    Scene sc = random_scene(rng2);
    std::uniform_real_distribution<double> U(0, 1);
    auto q = [](double v) { return std::round(v * 4) / 4; };
    const int kind = int(U(rng2) * 3);
    for (int k = 0; k < 4; ++k) {
      const double r = q(1 + U(rng2) * (std::min(sc.bw, sc.bh) / 2 - 1));
      sc.brx[k] = kind == 0 ? (k ? sc.brx[0] : r) : q(U(rng2) * sc.bw / 2);
      sc.bry[k] = kind == 0 ? sc.brx[k] : kind == 1 ? sc.brx[k] : q(U(rng2) * sc.bh / 2);
      // Que quepan: cada radio a lo sumo medio lado (redondeado hacia abajo).
      sc.brx[k] = std::min(sc.brx[k], std::floor(sc.bw * 2) / 4); sc.bry[k] = std::min(sc.bry[k], std::floor(sc.bh * 2) / 4);
      if (sc.brx[k] <= 0 || sc.bry[k] <= 0) sc.brx[k] = sc.bry[k] = 0;
    }
    if (kind == 2) ++round_elliptic_box;
    if (sc.blur == 0) ++round_sharp;
    const auto spans = paint(commands(sc, true), false);
    const auto oracle = paint(commands(sc, true), true);
    const auto flat = paint(commands(sc, false), false);
    const int u = 100 + t;
    if (spans.status != s::Status::ok) std::fprintf(stderr, "  caso %d: estado %d, motivo %d\n", u, int(spans.status), int(spans.refused));
    require(spans.status == s::Status::ok && spans.refused == resolved::Refusal::none, "la sombra con radio bajo recorte redondeado se pinta", u);
    require(oracle.status == s::Status::ok && flat.status == s::Status::ok, "oraculo y recorte rectangular la pintan", u);
    if (spans.status != s::Status::ok || oracle.status != s::Status::ok || flat.status != s::Status::ok) continue;
    ++round_scenes; if (sc.clips.size() > 1) ++round_nested;
    require(spans.pixels == oracle.pixels, "con radio: tramos = oraculo byte a byte", u);
    require(spans.work == oracle.work && spans.clip_samples == oracle.clip_samples && spans.clip_tests == oracle.clip_tests, "con radio: tramos = oraculo en trabajo", u);
    // Las evaluaciones de Phi y de Psi cobradas son exactamente las hechas, en el
    // oraculo y en los tramos: el arco recortado de cada pixel decide que bordes
    // de subfila y de subcolumna se piden.
    require(oracle.evaluations == oracle.charged_evaluations && spans.evaluations == spans.charged_evaluations, "con radio: evaluaciones cobradas = hechas", u);
    require(spans.clip_pixels == 0 && spans.clip_lines == 0, "con radio no se cobra el camino rectangular", u);
    const double sg = sc.blur / 2;
    const RR S = figure_of(sc);
    const RR B{sc.bl, sc.bt, sc.bl + sc.bw, sc.bt + sc.bh, {sc.brx[0], sc.brx[1], sc.brx[2], sc.brx[3]}, {sc.bry[0], sc.bry[1], sc.bry[2], sc.bry[3]}};
    double rl = std::max(0.0, S.l - 4 * sg), rt = std::max(0.0, S.t - 4 * sg), rr = std::min(double(W), S.r + 4 * sg), rb = std::min(double(H), S.b + 4 * sg);
    for (const auto& k : sc.clips) { rl = std::max(rl, k.l); rt = std::max(rt, k.t); rr = std::min(rr, k.r); rb = std::min(rb, k.b); }
    const bool drawn = S.r > S.l && S.b > S.t && rr > rl && rb > rt;
    std::vector<char> corner(std::size_t(W) * H, 0);
    std::uint64_t off = 0, per_curve = 0, cut = 0;
    if (drawn)
      for (int y = int(std::floor(rt)); y < int(std::ceil(rb)); ++y)
        for (int x = int(std::floor(rl)); x < int(std::ceil(rr)); ++x) {
          bool hit = false;
          for (const auto& k : sc.clips) if (touches_corner(k, x, y)) { hit = true; ++per_curve; }
          if (!hit) continue;
          corner[std::size_t(y) * W + x] = 1; ++off;
          // Con desenfoque, un pixel entero dentro de los recortes que no toca B (o
          // queda entero en B) no necesita subceldas: su suma es la integral entera.
          const double pl = std::max(double(x), rl), pr = std::min(x + 1.0, rr), pt = std::max(double(y), rt), pb = std::min(y + 1.0, rb);
          bool whole = sc.blur > 0 && pr > pl && pb > pt;
          for (const auto& k : sc.clips)
            whole = whole && inside(k, pl, pt) && inside(k, pr, pt) && inside(k, pl, pb) && inside(k, pr, pb);
          const bool apart = pr <= B.l || pl >= B.r || pb <= B.t || pt >= B.b;
          const bool within = in_rr(B, pl, pt) && in_rr(B, pr, pt) && in_rr(B, pl, pb) && in_rr(B, pr, pb);
          if (!(whole && (apart || within))) ++cut;
        }
    // El cobro acota lo que se hace: cada pixel de esquina prueba sus cuatro
    // vertices en cada curva cuyas cajas toca (shadow_clip_tests); el que suma
    // subceldas prueba cada curva en, como mucho, sus 256 centros
    // (clip_corner_samples, por pixel y curva) e integra sus subceldas
    // (corner_samples, una vez por pixel).
    if (spans.clip_tests < per_curve) std::fprintf(stderr, "  caso %d: cobrado %llu, contado %llu\n", u, (unsigned long long)spans.clip_tests, (unsigned long long)per_curve);
    require(spans.clip_tests >= per_curve, "shadow_clip_tests cubre cada pixel de esquina de cada curva, contados aqui", u);
    require(spans.clip_samples >= cut * sc.clips.size(), "clip_corner_samples cubre cada curva de cada pixel que suma subceldas", u);
    require(spans.corner_samples >= cut, "corner_samples cubre cada pixel de esquina que suma subceldas", u);
    round_corner += off; round_cut += cut;
    const unsigned alpha = byte_of(sc.color[3]);
    const unsigned ch[3] = {byte_of(sc.color[2]), byte_of(sc.color[1]), byte_of(sc.color[0])};
    int far = 0;
    for (int y = 0; y < H && far < 3; ++y)
      for (int x = 0; x < W; ++x) {
        const std::uint8_t* got = spans.pixels.data() + (std::size_t(y) * W + x) * 4;
        const std::uint8_t* plain = flat.pixels.data() + (std::size_t(y) * W + x) * 4;
        if (!corner[std::size_t(y) * W + x]) {
          if (!std::equal(got, got + 4, plain)) { require(false, "con radio, fuera de las esquinas igual que con recorte rectangular", u); far = 3; break; }
          continue;
        }
        if ((x + 2 * y) % 3) continue;
        const double pl = std::max(double(x), rl), pr = std::min(x + 1.0, rr), pt = std::max(double(y), rt), pb = std::min(y + 1.0, rb);
        double cover = 0;
        if (pr > pl && pb > pt)
          for (int j = 0; j < 16; ++j) {
            const double y0 = pt + j * (pb - pt) / 16, y1 = j == 15 ? pb : pt + (j + 1) * (pb - pt) / 16;
            const double cy = pt + (j + .5) * (pb - pt) / 16;
            int open = -1;
            for (int i = 0; i <= 16; ++i) {
              bool in = false;
              if (i < 16) {
                const double cx = pl + (i + .5) * (pr - pl) / 16;
                in = !in_rr(B, cx, cy);
                for (const auto& k : sc.clips) in = in && inside(k, cx, cy);
                if (in && sg == 0) in = in_rr(S, cx, cy);
              }
              if (in && open < 0) open = i;
              if (!in && open >= 0) {
                const double xa = pl + open * (pr - pl) / 16, xb = i == 16 ? pr : pl + i * (pr - pl) / 16;
                cover += sg == 0 ? (xb - xa) * (y1 - y0) : figure_integral(S, xa, xb, y0, y1, sg);
                open = -1;
              }
            }
          }
        cover = std::clamp(cover, 0.0, 1.0);
        const unsigned uu = unsigned(cover * 255 + .5), sa = mul(alpha, uu), inv = 255 - sa;
        std::uint8_t want[4];
        for (int c = 0; c < 3; ++c) want[c] = std::uint8_t(mul(ch[c], sa) + mul(255, inv));
        want[3] = std::uint8_t(sa + mul(255, inv));
        ++round_compared;
        int worst = 0;
        for (int c = 0; c < 4; ++c) worst = std::max(worst, std::abs(int(got[c]) - int(want[c])));
        if (worst == 1) ++round_off;
        if (worst > 1) {
          if (far < 3) std::fprintf(stderr, "  caso %d pixel (%d,%d): cobertura aqui %.5f, byte %u frente a %u\n", u, x, y, cover, unsigned(got[3]), unsigned(want[3]));
          ++far;
        }
      }
    require(far == 0, "con radio: cada pixel de esquina comparado es la sombra recortada escrita aqui (a un nivel)", u);
  }
  require(round_scenes == 64, "todas las escenas con radio se pintan");
  require(round_nested > 10 && round_elliptic_box > 10 && round_sharp > 3, "hay anidados, cajas elipticas y sin desenfoque");
  require(round_compared > 3000, "hay pixeles de esquina con radio que comparar");
  std::printf("sombras con radio bajo recorte redondeado: %d escenas (%d anidadas, %d cajas elipticas, %d sin desenfoque), %llu pixeles de esquina (%llu por subceldas), %llu comparados con la integral escrita aqui (%llu a un nivel)\n",
              round_scenes, round_nested, round_elliptic_box, round_sharp, (unsigned long long)round_corner, (unsigned long long)round_cut, (unsigned long long)round_compared, (unsigned long long)round_off);
  require(scenes == 160, "todas las escenas se pintan");
  require(nested > 20 && elliptic > 40, "hay recortes anidados y elipticos");
  require(clipped_pixels > 10000, "hay pixeles de esquina que comparar");
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::printf("sombras bajo recorte redondeado: %d escenas (%d anidadas, %d con radios por esquina o elipticos), %llu pixeles de esquina comparados con la definicion escrita aqui (%llu a un nivel), resto igual al recorte rectangular, tramos = oraculo\n",
              scenes, nested, elliptic, (unsigned long long)compared, (unsigned long long)off_by_one);
  return 0;
}
