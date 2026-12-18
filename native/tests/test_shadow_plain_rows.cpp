// Render propio, T4.2, decimoseptimo paso: sombras con radios sin calcular lo
// que da cero. En una fila especial (que toca una zona de muesca o una caja de
// esquina de B) el pintado llama a Tables::cover en cada pixel de la fila; dos
// atajos evitan calcular lo que no cambia el resultado:
//  - plain_span: las columnas fuera de toda zona activa en la fila y lejos de
//    las cajas de esquina de B dan rect sin calcular nada;
//  - notch sin la parte en B cuando la columna o la fila del pixel no toca el
//    rectangulo de B (esa parte es 0 exacto).
// Esta prueba fija:
//  1. en 600 figuras al azar (radios por esquina y elipticos, extension,
//     desplazamiento, desenfoque, posicion fraccionaria, origen lejano y el
//     rectangulo del dibujo a veces cortado), la cobertura de cada pixel de
//     cada fila especial es la misma, bit a bit, con los dos atajos, sin
//     ninguno y con cada uno solo, recorriendo las filas en otro orden y las
//     columnas al reves; y en todo pixel del tramo llano, sin atajos, cover
//     devuelve rect bit a bit;
//  2. que los atajos se usan de verdad (pixeles en el tramo llano y pixeles sin
//     parte en B por encima de un minimo);
//  4. que unas mismas tablas, vueltas a formar para otra figura (la misma
//     desplazada en x, con las mismas filas), dan lo mismo que unas nuevas:
//     el tramo llano guardado de la figura anterior no sirve para la nueva;
//  3. en 240 escenas al azar con tarjetas con sombra, a veces bajo un recorte
//     redondeado, el cuadro sale con los mismos bytes y el mismo trabajo con
//     los atajos y sin ellos, por tramos y por el oraculo.
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include "../src/rendering/software/shadow_math.h"
#include <algorithm>
#include <array>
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
namespace rs = aether::rendering::software::rounded_shadow;
namespace sm = aether::rendering::software::shadow_math;

namespace {
int failures = 0;
void require(bool ok, const char* what, int t = -1) {
  if (!ok) { std::fprintf(stderr, "FAIL caso %d: %s\n", t, what); ++failures; }
}
double q4(double v) { return std::round(v * 4) / 4; }

struct Figure {
  rs::Box s{}, b{}, r{};
  rs::Radii sr{}, br{};
  double sigma{};
  int x0{}, x1{}, y0{}, y1{};
};

bool random_figure(std::mt19937& rng, int t, Figure& f) {
  std::uniform_real_distribution<double> U(0, 1);
  const double w = q4(6 + U(rng) * 120), h = q4(5 + U(rng) * 80);
  const double e = t % 5 == 0 ? 0 : q4(-4 + U(rng) * 10);
  const double sigmas[] = {.5, 1, 2.5, 6, 12};
  f.sigma = t % 3 == 0 ? sigmas[t % 5] : q4(.25 + U(rng) * 14);
  const bool elliptic = U(rng) < .6;
  for (int k = 0; k < 4; ++k) {
    f.br.x[k] = U(rng) < .15 ? 0 : q4(U(rng) * w / 2);
    f.br.y[k] = elliptic ? (U(rng) < .15 ? 0 : q4(U(rng) * h / 2)) : std::min(f.br.x[k], h / 2);
    if (f.br.x[k] == 0 || f.br.y[k] == 0) f.br.x[k] = f.br.y[k] = 0;
  }
  if (t % 7 == 0) for (int k = 0; k < 4; ++k) f.br.x[k] = f.br.y[k] = 0;  // B sin radios: solo muescas de S
  // Origen: cerca de 0, o lejano; parte fraccionaria en cuartos o al azar.
  const int ox = U(rng) < .3 ? int(U(rng) * 4000) : 20, oy = U(rng) < .3 ? int(U(rng) * 4000) : 20;
  const double fl = U(rng) < .5 ? q4(U(rng) * 8) : U(rng) * 8, ft = U(rng) < .5 ? q4(U(rng) * 8) : U(rng) * 8;
  const double dx = q4(-8 + U(rng) * 16), dy = q4(-8 + U(rng) * 16);
  f.b = {ox + fl, oy + ft, ox + fl + w, oy + ft + h};
  f.s = {f.b.l - e + dx, f.b.t - e + dy, f.b.r + e + dx, f.b.b + e + dy};
  if (!(f.s.r > f.s.l && f.s.b > f.s.t)) return false;
  f.sr = rs::spread_radii(f.br, e, f.s.r - f.s.l, f.s.b - f.s.t);
  if (!rs::any_radius(f.sr) && !rs::any_radius(f.br)) return false;
  if (!rs::shape_fits(f.sr, f.sigma)) return false;
  const double m = 4 * f.sigma;
  f.r = {std::min(f.s.l, f.b.l) - m, std::min(f.s.t, f.b.t) - m, std::max(f.s.r, f.b.r) + m, std::max(f.s.b, f.b.b) + m};
  // A veces el dibujo queda cortado (borde del cuadro o recorte rectangular).
  if (U(rng) < .3) {
    const double cw = f.r.r - f.r.l, ch = f.r.b - f.r.t;
    f.r.l += q4(U(rng) * cw * .4); f.r.r -= q4(U(rng) * cw * .4);
    f.r.t += q4(U(rng) * ch * .4); f.r.b -= q4(U(rng) * ch * .4);
  }
  f.x0 = int(std::floor(f.r.l)); f.x1 = int(std::ceil(f.r.r));
  f.y0 = int(std::floor(f.r.t)); f.y1 = int(std::ceil(f.r.b));
  return f.x1 > f.x0 && f.y1 > f.y0;
}

using Tables = rs::Tables<std::vector<double>, std::vector<int>>;
Tables make(const Figure& f) {
  Tables tab({}, {}, {}, {}, {}, {});
  tab.shape(f.s, f.sr, f.b, f.br, f.sigma, f.r, f.x0, f.x1, f.y0, f.y1);
  tab.fill();
  return tab;
}
struct Pix { double rect, all_x, all_y; };
Pix axes(const Figure& f, int x, int y) {
  const double lo = std::max(double(x), f.r.l), hi = std::min(double(x) + 1, f.r.r);
  const double tl = std::max(double(y), f.r.t), th = std::min(double(y) + 1, f.r.b);
  const double ca = sm::integral(lo, hi, f.s.l, f.s.r, f.sigma), ce = sm::integral(std::max(lo, f.b.l), std::min(hi, f.b.r), f.s.l, f.s.r, f.sigma);
  const double ra = sm::integral(tl, th, f.s.t, f.s.b, f.sigma), re = sm::integral(std::max(tl, f.b.t), std::min(th, f.b.b), f.s.t, f.s.b, f.sigma);
  return {sm::cover(ca, ra, ce, re), ca, ra};
}
bool same_bits(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }

// Coberturas de las filas especiales con los interruptores dados; order: 0 filas
// en orden y columnas en orden, 1 filas al azar y columnas al reves.
std::vector<double> covers(const Figure& f, const std::vector<int>& rows, bool plain, bool ex, int order, std::mt19937& rng) {
  rs::cover_plain_off = !plain; rs::notch_ex_off = !ex;
  Tables tab = make(f);
  const std::size_t nx = std::size_t(f.x1 - f.x0);
  std::vector<double> out(rows.size() * nx, 0.0);
  std::vector<std::size_t> idx(rows.size());
  for (std::size_t i = 0; i < idx.size(); ++i) idx[i] = i;
  if (order == 1) std::shuffle(idx.begin(), idx.end(), rng);
  for (std::size_t i : idx) {
    const int y = rows[i];
    for (int j = 0; j < f.x1 - f.x0; ++j) {
      const int x = order == 1 ? f.x1 - 1 - j : f.x0 + j;
      const Pix a = axes(f, x, y);
      out[i * nx + std::size_t(x - f.x0)] = tab.cover(x, y, a.rect, a.all_x, a.all_y);
    }
  }
  rs::cover_plain_off = false; rs::notch_ex_off = false;
  return out;
}

// Coberturas de las filas dadas con unas tablas ya llenas, de la ultima fila a
// la primera si reverse (asi la primera fila pedida es la ultima de la pasada
// anterior).
std::vector<double> covers_on(Tables& tab, const Figure& f, const std::vector<int>& rows, bool reverse) {
  const std::size_t nx = std::size_t(f.x1 - f.x0);
  std::vector<double> out(rows.size() * nx, 0.0);
  for (std::size_t k = 0; k < rows.size(); ++k) {
    const std::size_t i = reverse ? rows.size() - 1 - k : k;
    for (int x = f.x0; x < f.x1; ++x) {
      const Pix a = axes(f, x, rows[i]);
      out[i * nx + std::size_t(x - f.x0)] = tab.cover(x, rows[i], a.rect, a.all_x, a.all_y);
    }
  }
  return out;
}

// --- Parte 3: escenas pintadas -------------------------------------------------
constexpr int W = 320, H = 240;
struct Card { double l, t, w, h, rx[4], ry[4]; double ox, oy, blur, spread; std::array<float, 4> col; };
struct Scene { std::vector<Card> cards; bool clip{}; double cl{}, ct{}, cr{}, cb{}, crx[4]{}, cry[4]{}; };

std::vector<p::Command> commands(const Scene& sc) {
  std::vector<p::Command> c{p::Fill{{0, 0, float(W), float(H)}, {}, {1, 1, 1, 1}}};
  if (sc.clip)
    c.push_back(p::PushClip{{float(sc.cl), float(sc.ct), float(sc.cr - sc.cl), float(sc.cb - sc.ct)},
                            aether_corner_radii{float(sc.crx[0]), float(sc.cry[0]), float(sc.crx[1]), float(sc.cry[1]),
                                                float(sc.crx[2]), float(sc.cry[2]), float(sc.crx[3]), float(sc.cry[3])}});
  for (const Card& b : sc.cards) {
    const aether_corner_radii br{float(b.rx[0]), float(b.ry[0]), float(b.rx[1]), float(b.ry[1]),
                                 float(b.rx[2]), float(b.ry[2]), float(b.rx[3]), float(b.ry[3])};
    c.push_back(p::BoxShadow{{float(b.l), float(b.t), float(b.w), float(b.h)}, br,
                             aether_shadow{float(b.ox), float(b.oy), float(b.blur), float(b.spread), {b.col[0], b.col[1], b.col[2], b.col[3]}, 0}});
  }
  if (sc.clip) c.push_back(p::PopClip{});
  return c;
}

struct Out { std::vector<std::uint8_t> pixels; std::uint64_t work{}, evaluations{}, plain{}, skipped{}; s::Status status{}; };
Out paint(std::vector<p::Command> cmds, bool reference, bool shortcuts) {
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  auto prepared = p::prepare(p::Snapshot{std::move(cmds)});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { std::fprintf(stderr, "FAIL prepare\n"); std::exit(1); }
  rs::rs_calls = 0; rs::rs_plain = 0; rs::rs_ex_skipped = 0;
  rs::cover_plain_off = !shortcuts; rs::notch_ex_off = !shortcuts;
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  rs::cover_plain_off = false; rs::notch_ex_off = false;
  Out out; out.status = r.status; out.work = r.pixel_budget; out.evaluations = rs::rs_calls;
  out.plain = rs::rs_plain; out.skipped = rs::rs_ex_skipped;
  if (r.status != s::Status::ok) return out;
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
  out.pixels.assign(view.begin(), view.end());
  return out;
}

Scene random_scene(std::mt19937& rng) {
  std::uniform_real_distribution<double> U(0, 1);
  Scene sc;
  const int n = 1 + int(U(rng) * 4);
  for (int i = 0; i < n; ++i) {
    Card b{};
    b.w = q4(12 + U(rng) * 110); b.h = q4(10 + U(rng) * 80);
    b.l = U(rng) < .5 ? q4(-20 + U(rng) * (W - b.w + 30)) : -20 + U(rng) * (W - b.w + 30);
    b.t = U(rng) < .5 ? q4(-20 + U(rng) * (H - b.h + 30)) : -20 + U(rng) * (H - b.h + 30);
    const bool elliptic = U(rng) < .6;
    for (int k = 0; k < 4; ++k) {
      b.rx[k] = U(rng) < .15 ? 0 : q4(U(rng) * b.w / 2);
      b.ry[k] = elliptic ? (U(rng) < .15 ? 0 : q4(U(rng) * b.h / 2)) : std::min(b.rx[k], b.h / 2);
      if (b.rx[k] == 0 || b.ry[k] == 0) b.rx[k] = b.ry[k] = 0;
    }
    if (b.rx[0] + b.rx[1] + b.rx[2] + b.rx[3] == 0) b.rx[0] = b.ry[0] = q4(std::min(b.w, b.h) / 3);
    b.ox = q4(-8 + U(rng) * 16); b.oy = q4(-8 + U(rng) * 16);
    b.spread = q4(-4 + U(rng) * 9);
    b.blur = U(rng) < .08 ? 0 : q4(.5 + U(rng) * 24);
    b.col = {float(U(rng)), float(U(rng)), float(U(rng)), float(.3 + U(rng) * .7)};
    sc.cards.push_back(b);
  }
  if (U(rng) < .5) {
    sc.clip = true;
    sc.cl = q4(2 + U(rng) * 40); sc.ct = q4(2 + U(rng) * 40);
    sc.cr = q4(W - 2 - U(rng) * 60); sc.cb = q4(H - 2 - U(rng) * 50);
    for (int k = 0; k < 4; ++k) {
      sc.crx[k] = q4(U(rng) * 60); sc.cry[k] = U(rng) < .5 ? sc.crx[k] : q4(U(rng) * 50);
      if (sc.crx[k] == 0 || sc.cry[k] == 0) sc.crx[k] = sc.cry[k] = 0;
    }
  }
  return sc;
}
} // namespace

int main() {
  std::mt19937 rng(20261217);
  // 1 y 2: tablas.
  unsigned long long figures = 0, compared = 0, plain_pixels = 0, plain_rect = 0, ex_skipped = 0, nonzero_plain = 0, reshaped = 0;
  for (int t = 0; figures < 600 && t < 4000; ++t) {
    Figure f;
    if (!random_figure(rng, t, f)) continue;
    {
      Tables probe({}, {}, {}, {}, {}, {});
      probe.shape(f.s, f.sr, f.b, f.br, f.sigma, f.r, f.x0, f.x1, f.y0, f.y1);
      if (probe.work().doubles > rs::max_doubles) continue;
    }
    ++figures;
    Tables rows_of = make(f);
    std::vector<int> rows;
    for (int y = f.y0; y < f.y1; ++y) if (rows_of.special_row(y)) rows.push_back(y);
    rs::rs_plain = 0; rs::rs_ex_skipped = 0;
    const std::vector<double> both = covers(f, rows, true, true, 0, rng);
    plain_pixels += rs::rs_plain; ex_skipped += rs::rs_ex_skipped;
    const std::vector<double> none = covers(f, rows, false, false, 0, rng);
    const std::vector<double> only_plain = covers(f, rows, true, false, 1, rng);
    const std::vector<double> only_ex = covers(f, rows, false, true, 1, rng);
    const std::vector<double> both_shuffled = covers(f, rows, true, true, 1, rng);
    bool same = true;
    for (std::size_t i = 0; i < both.size(); ++i)
      if (!same_bits(both[i], none[i]) || !same_bits(both[i], only_plain[i]) || !same_bits(both[i], only_ex[i]) || !same_bits(both[i], both_shuffled[i])) same = false;
    require(same, "los atajos cambian la cobertura de algun pixel", t);
    compared += both.size();
    // Sin atajos, cover devuelve rect bit a bit en todo el tramo llano.
    Tables plain_tab = make(f);
    rs::cover_plain_off = true;
    bool rect_ok = true;
    for (int y : rows) {
      const std::pair<int, int> span = plain_tab.plain_span(y);
      require(span.first >= f.x0 && span.second <= f.x1 && (span.first <= span.second), "tramo llano fuera del dibujo", t);
      for (int x = span.first; x < span.second; ++x) {
        const Pix a = axes(f, x, y);
        const double v = plain_tab.cover(x, y, a.rect, a.all_x, a.all_y);
        if (!same_bits(v, a.rect)) rect_ok = false;
        ++plain_rect;
        if (a.rect != 0) ++nonzero_plain;
      }
    }
    rs::cover_plain_off = false;
    require(rect_ok, "en el tramo llano cover no devuelve rect", t);
    // 4: las mismas tablas, vueltas a formar para la figura desplazada en x.
    if (!rows.empty()) {
      Figure g = f;
      const double dx = 37.25 + double(t % 5);
      g.s.l += dx; g.s.r += dx; g.b.l += dx; g.b.r += dx; g.r.l += dx; g.r.r += dx;
      g.x0 = int(std::floor(g.r.l)); g.x1 = int(std::ceil(g.r.r));
      Tables reused = make(f);
      (void)covers_on(reused, f, rows, false);
      reused.shape(g.s, g.sr, g.b, g.br, g.sigma, g.r, g.x0, g.x1, g.y0, g.y1);
      reused.fill();
      Tables fresh = make(g);
      const std::vector<double> again = covers_on(reused, g, rows, true), want = covers_on(fresh, g, rows, true);
      bool same_again = true;
      for (std::size_t i = 0; i < want.size(); ++i) if (!same_bits(again[i], want[i])) same_again = false;
      require(same_again, "unas tablas vueltas a formar no dan lo mismo que unas nuevas", t);
      ++reshaped;
    }
  }
  std::printf("tablas: %llu figuras, %llu coberturas comparadas en 5 pasadas; tramo llano %llu pixeles (%llu revisados sin atajo, %llu con cobertura no nula); %llu llamadas a la suma de muescas sin la parte en B; %llu tablas vueltas a formar\n",
              figures, compared, plain_pixels, plain_rect, nonzero_plain, ex_skipped, reshaped);
  require(reshaped > 500, "pocas tablas vueltas a formar");
  require(figures == 600, "no se generaron 600 figuras");
  require(plain_pixels > 50000 && nonzero_plain > 20000, "el tramo llano casi no se usa");
  require(ex_skipped > 50000, "la parte en B casi nunca se salta");

  // 3: escenas.
  int painted = 0, refused = 0;
  unsigned long long plain_used = 0, skipped_used = 0;
  for (int t = 0; t < 240; ++t) {
    const Scene sc = random_scene(rng);
    const auto cmds = commands(sc);
    const Out a = paint(cmds, false, true), b = paint(cmds, false, false), c = paint(cmds, true, true), d = paint(cmds, true, false);
    require(a.status == b.status && a.status == c.status && a.status == d.status, "el estado cambia", t);
    if (a.status != s::Status::ok) { ++refused; continue; }
    ++painted;
    require(a.pixels == b.pixels && a.pixels == c.pixels && a.pixels == d.pixels, "los bytes cambian con los atajos o entre rutas", t);
    require(a.work == b.work && a.work == c.work && a.work == d.work, "el trabajo cobrado cambia", t);
    require(a.evaluations == b.evaluations && c.evaluations == d.evaluations, "las evaluaciones cambian con los atajos", t);
    require(b.plain == 0 && b.skipped == 0 && d.plain == 0 && d.skipped == 0, "los atajos se usan apagados", t);
    plain_used += a.plain + c.plain; skipped_used += a.skipped + c.skipped;
  }
  std::printf("escenas: %d pintadas (%d rechazadas) por tramos y por oraculo, con y sin atajos: mismos bytes y trabajo; %llu pixeles por el tramo llano y %llu sin parte en B\n",
              painted, refused, plain_used, skipped_used);
  require(painted >= 200, "pocas escenas pintadas");
  require(plain_used > 50000 && skipped_used > 20000, "los atajos casi no se usan al pintar");
  if (failures) return 1;
  std::puts("ok");
  return 0;
}
