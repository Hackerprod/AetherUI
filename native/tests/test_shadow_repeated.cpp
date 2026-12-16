// Render propio, T4.2, undecimo paso: sombras con radios repetidas. Una sombra
// con radios cuyo dibujo no suma celdas de ningun recorte se calcula en
// coordenadas locales (origen en su primer pixel), y otra con la misma geometria
// local bit a bit usa las tablas de la primera y la cobertura ya calculada de
// sus pixeles de arco. Esta prueba fija, en escenas al azar con varias copias de
// una tarjeta con sombra (radios por esquina y elipticos, desenfoque, extension
// y desplazamiento al azar) movidas un numero entero de pixeles, con colores
// distintos, a veces solapadas, cortadas por el borde del cuadro o bajo un
// recorte redondeado que corta a algunas y no a otras:
// A veces una copia cambia una sola cosa (desenfoque, extension, desplazamiento,
// un radio o la parte fraccionaria de la posicion) y no debe reutilizar.
//  1. que el cuadro sale con los mismos bytes con reutilizacion y sin ella
//     (rs_no_reuse), con los tramos y con el oraculo;
//  2. que tramos y oraculo cobran el mismo trabajo, y que las evaluaciones de
//     Phi y de Psi hechas son las cobradas, con reutilizacion y sin ella;
//  3. que con dos o mas copias enteras sin recorte que corte se hacen menos
//     evaluaciones con reutilizacion, y que hay al menos 40 escenas donde se
//     reutiliza (si no, la prueba no probaria nada);
//  4. que las tablas locales dan la misma cobertura que las absolutas salvo el
//     redondeo: en geometrias al azar desplazadas hasta 4000 pixeles, la mayor
//     diferencia de cobertura por pixel es menor que 1e-9 y se cuentan los
//     pixeles cuyo byte cambia (se informa; el cuadro real no cambia en las 32
//     escenas del banco, comparado byte a byte).
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace s = aether::rendering::software;
namespace rs = aether::rendering::software::rounded_shadow;

namespace {
int failures = 0;
void require(bool ok, const char* what, int t = -1) {
  if (!ok) { std::fprintf(stderr, "FAIL caso %d: %s\n", t, what); ++failures; }
}
constexpr int W = 320, H = 240;

struct Card { double l, t, w, h, rx[4], ry[4]; double ox, oy, blur, spread; };
struct Scene {
  Card base{};
  std::vector<Card> copies;                 // la base movida; a veces con un cambio
  std::vector<int> varied;                  // 1: la copia cambia algo ademas de moverse
  std::vector<std::pair<int, int>> moves;   // desplazamiento entero de cada copia
  std::vector<std::array<float, 4>> colors;
  bool clip{};
  double cl{}, ct{}, cr{}, cb{}, crx[4]{}, cry[4]{};
};

std::vector<p::Command> commands(const Scene& sc) {
  std::vector<p::Command> c{p::Fill{{0, 0, float(W), float(H)}, {}, {1, 1, 1, 1}}};
  if (sc.clip)
    c.push_back(p::PushClip{{float(sc.cl), float(sc.ct), float(sc.cr - sc.cl), float(sc.cb - sc.ct)},
                            aether_corner_radii{float(sc.crx[0]), float(sc.cry[0]), float(sc.crx[1]), float(sc.cry[1]),
                                                float(sc.crx[2]), float(sc.cry[2]), float(sc.crx[3]), float(sc.cry[3])}});
  for (std::size_t i = 0; i < sc.copies.size(); ++i) {
    const Card& b = sc.copies[i];
    const aether_corner_radii br{float(b.rx[0]), float(b.ry[0]), float(b.rx[1]), float(b.ry[1]),
                                 float(b.rx[2]), float(b.ry[2]), float(b.rx[3]), float(b.ry[3])};
    const auto& col = sc.colors[i];
    c.push_back(p::BoxShadow{{float(b.l), float(b.t), float(b.w), float(b.h)}, br,
                             aether_shadow{float(b.ox), float(b.oy), float(b.blur), float(b.spread), {col[0], col[1], col[2], col[3]}, 0}});
  }
  if (sc.clip) c.push_back(p::PopClip{});
  return c;
}

struct Out { std::vector<std::uint8_t> pixels; std::uint64_t work{}, evaluations{}, charged{}, terms_done{}, terms_charged{}; s::Status status{}; };
Out paint(std::vector<p::Command> cmds, bool reference, bool reuse) {
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  auto prepared = p::prepare(p::Snapshot{std::move(cmds)});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { std::fprintf(stderr, "FAIL prepare\n"); std::exit(1); }
  rs::rs_calls = 0; rs::rs_terms = 0; rs::rs_terms_unused = 0; rs::rs_memo_hits = 0; rs::rs_no_reuse = !reuse;
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  rs::rs_no_reuse = false;
  Out out; out.status = r.status; out.work = r.pixel_budget;
  out.evaluations = rs::rs_calls; out.charged = r.cost[s::CostKind::shadow_corner_evaluations];
  // Terminos de cada pixel de zona (usados o no) y busquedas en la memoria de arco.
  out.terms_done = rs::rs_terms + rs::rs_terms_unused + rs::rs_memo_hits;
  out.terms_charged = r.cost[s::CostKind::shadow_corner_terms];
  if (r.status != s::Status::ok) return out;
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
  out.pixels.assign(view.begin(), view.end());
  return out;
}

double q4(double v) { return std::round(v * 4) / 4; }

Scene random_scene(std::mt19937& rng) {
  std::uniform_real_distribution<double> U(0, 1);
  Scene sc;
  Card& b = sc.base;
  b.w = q4(24 + U(rng) * 70); b.h = q4(18 + U(rng) * 50);
  b.l = q4(8 + U(rng) * 30); b.t = q4(8 + U(rng) * 30);
  const bool elliptic = U(rng) < .6;
  for (int k = 0; k < 4; ++k) {
    b.rx[k] = U(rng) < .15 ? 0 : q4(U(rng) * b.w / 2);
    b.ry[k] = elliptic ? (U(rng) < .15 ? 0 : q4(U(rng) * b.h / 2)) : std::min(b.rx[k], b.h / 2);
    if (b.rx[k] == 0 || b.ry[k] == 0) b.rx[k] = b.ry[k] = 0;
  }
  if (b.rx[0] + b.rx[1] + b.rx[2] + b.rx[3] == 0) { b.rx[0] = b.ry[0] = q4(std::min(b.w, b.h) / 3); }
  b.ox = q4(-6 + U(rng) * 12); b.oy = q4(-6 + U(rng) * 12);
  b.spread = q4(-3 + U(rng) * 7);
  b.blur = U(rng) < .1 ? 0 : q4(1 + U(rng) * 20);
  const int copies = 2 + int(U(rng) * 4);
  for (int i = 0; i < copies; ++i) {
    // Rejilla con paso entero; a veces una copia sobre otra o pegada al borde.
    int dx = int(U(rng) * 3) * int(b.w + 30 + U(rng) * 8), dy = int(U(rng) * 3) * int(b.h + 30 + U(rng) * 8);
    if (U(rng) < .15) { dx = int(U(rng) * 20); dy = int(U(rng) * 20); }
    if (U(rng) < .1) dx = W - int(b.l + b.w / 2);
    sc.moves.push_back({dx, dy});
    sc.colors.push_back({float(U(rng)), float(U(rng)), float(U(rng)), float(.3 + U(rng) * .7)});
    Card c = b; c.l += dx; c.t += dy;
    // A veces la copia cambia una sola cosa: la geometria local ya no es la
    // misma y no puede usar las tablas de la base (cada parte de la clave).
    int varied = 0;
    if (i > 0 && U(rng) < .3) {
      varied = 1;
      switch (int(U(rng) * 7)) {
        case 0: c.blur += 1; break;
        case 1: c.spread += .25; break;
        case 2: c.ox += .25; break;
        case 3: c.oy -= .25; break;
        case 4: { const int k = int(U(rng) * 4); if (c.rx[k] > 1) { c.rx[k] -= .25; } else varied = 0; break; }
        case 5: { const int k = int(U(rng) * 4); if (c.ry[k] > 1) { c.ry[k] -= .25; } else varied = 0; break; }
        default: c.l += .25; break;  // otra parte fraccionaria de la posicion
      }
    }
    sc.copies.push_back(c); sc.varied.push_back(varied);
  }
  if (U(rng) < .5) {
    sc.clip = true;
    sc.cl = q4(2 + U(rng) * 30); sc.ct = q4(2 + U(rng) * 30);
    sc.cr = q4(W - 2 - U(rng) * 60); sc.cb = q4(H - 2 - U(rng) * 50);
    for (int k = 0; k < 4; ++k) {
      sc.crx[k] = q4(U(rng) * 60); sc.cry[k] = U(rng) < .5 ? sc.crx[k] : q4(U(rng) * 50);
      if (sc.crx[k] == 0 || sc.cry[k] == 0) sc.crx[k] = sc.cry[k] = 0;
    }
  }
  return sc;
}

// Parte 4: tablas absolutas frente a locales.
void local_tables(std::mt19937& rng, double& worst, unsigned long long& flips, unsigned long long& pixels) {
  std::uniform_real_distribution<double> U(0, 1);
  const double w = q4(20 + U(rng) * 80), h = q4(16 + U(rng) * 60), e = q4(-3 + U(rng) * 7), sigma = q4(.5 + U(rng) * 10);
  rs::Radii hole{};
  for (int k = 0; k < 4; ++k) {
    hole.x[k] = U(rng) < .15 ? 0 : q4(U(rng) * w / 2); hole.y[k] = U(rng) < .15 ? 0 : q4(U(rng) * h / 2);
    if (hole.x[k] == 0 || hole.y[k] == 0) hole.x[k] = hole.y[k] = 0;
  }
  if (!rs::any_radius(hole)) hole.x[0] = hole.y[0] = q4(std::min(w, h) / 3);
  // Origen entero grande y parte fraccionaria al azar (cuartos y al azar).
  const int ox = int(U(rng) * 4000), oy = int(U(rng) * 4000);
  const double fl = U(rng) < .5 ? q4(U(rng) * 8) : U(rng) * 8, ft = U(rng) < .5 ? q4(U(rng) * 8) : U(rng) * 8;
  const double dx = q4(-6 + U(rng) * 12), dy = q4(-6 + U(rng) * 12);
  const rs::Box b{ox + fl, oy + ft, ox + fl + w, oy + ft + h};
  const rs::Box src{b.l - e + dx, b.t - e + dy, b.r + e + dx, b.b + e + dy};
  if (!(src.r > src.l && src.b > src.t)) return;
  const rs::Radii fig = rs::spread_radii(hole, e, src.r - src.l, src.b - src.t);
  if (!rs::shape_fits(fig, sigma)) return;
  const rs::Box rr{std::min(src.l, b.l) - 4 * sigma, std::min(src.t, b.t) - 4 * sigma, std::max(src.r, b.r) + 4 * sigma, std::max(src.b, b.b) + 4 * sigma};
  const int x0 = int(std::floor(rr.l)), x1 = int(std::ceil(rr.r)), y0 = int(std::floor(rr.t)), y1 = int(std::ceil(rr.b));
  rs::Tables<std::vector<double>, std::vector<int>> a({}, {}, {}, {}, {}, {}), l({}, {}, {}, {}, {}, {});
  a.shape(src, fig, b, hole, sigma, rr, x0, x1, y0, y1);
  const double lx = x0, ly = y0;
  l.shape({src.l - lx, src.t - ly, src.r - lx, src.b - ly}, fig, {b.l - lx, b.t - ly, b.r - lx, b.b - ly}, hole, sigma,
          {rr.l - lx, rr.t - ly, rr.r - lx, rr.b - ly}, 0, x1 - x0, 0, y1 - y0);
  a.fill(); l.fill();
  for (int y = y0; y < y1; ++y) {
    if (a.special_row(y) != l.special_row(y - y0)) { require(false, "fila especial distinta en tablas locales"); continue; }
    if (!a.special_row(y)) continue;
    for (int x = x0; x < x1; ++x) {
      const double ca = a.cover(x, y, .5, 1, 1), cl = l.cover(x - x0, y - y0, .5, 1, 1);
      const double d = std::abs(ca - cl);
      if (!(d <= 1e-9)) require(false, "cobertura local lejos de la absoluta");
      worst = std::max(worst, d); ++pixels;
      const auto byte = [](double v) { return int(std::floor(std::clamp(v, 0.0, 1.0) * 255 + .5)); };
      if (byte(ca) != byte(cl)) ++flips;
    }
  }
}

// Parte 5: copias bajo una ventana rectangular pequena que corta su soporte por
// los cuatro lados. Ahi el rectangulo pintado es la ventana para todas, asi que
// la clave no puede apoyarse en el: una copia que solo cambia el desenfoque, el
// desplazamiento (entero) o la posicion de la caja respecto de su sombra tiene
// que dar sus propios numeros. Una copia identica si reutiliza.
Card window_card(std::mt19937& rng) {
  std::uniform_real_distribution<double> U(0, 1);
  Card b{};
  b.w = q4(40 + U(rng) * 50); b.h = q4(30 + U(rng) * 40);
  b.l = q4(60 + U(rng) * 40); b.t = q4(50 + U(rng) * 30);
  for (int k = 0; k < 4; ++k) {
    b.rx[k] = U(rng) < .2 ? 0 : q4(1 + U(rng) * (b.w / 2 - 1));
    b.ry[k] = U(rng) < .5 ? std::min(b.rx[k], b.h / 2) : q4(1 + U(rng) * (b.h / 2 - 1));
    if (b.rx[k] == 0 || b.ry[k] == 0) b.rx[k] = b.ry[k] = 0;
  }
  b.rx[0] = q4(6 + U(rng) * 10); b.ry[0] = q4(6 + U(rng) * 10);  // la ventana cae sobre esta esquina
  b.ox = q4(-2 + U(rng) * 4); b.oy = q4(-2 + U(rng) * 4);
  b.spread = q4(U(rng) * 3);
  b.blur = q4(6 + U(rng) * 14);
  return b;
}

void window_scenes(std::mt19937& rng, int& checked, int& kinds_seen) {
  std::uniform_real_distribution<double> U(0, 1);
  bool seen[5]{};
  for (int t = 0; t < 200; ++t) {
    Scene sc;
    sc.base = window_card(rng);
    const Card& b = sc.base;
    sc.clip = true;  // radios 0: recorte rectangular
    sc.cl = q4(b.l - 4 + U(rng)); sc.ct = q4(b.t - 4 + U(rng));
    sc.cr = sc.cl + q4(10 + U(rng) * 6); sc.cb = sc.ct + q4(10 + U(rng) * 6);
    Card v = b;
    const int kind = t % 5;
    switch (kind) {
      case 0: v.blur += 1; break;                    // solo el desenfoque
      case 1: v.ox += 1; break;                      // la sombra se corre un pixel entero
      case 2: v.oy -= 1; break;
      case 3: v.l += 1; v.ox -= 1; break;            // la caja se corre, la sombra no
      default: v.t -= 1; v.oy += 1; break;
    }
    for (const Card& c : {b, b, v}) {
      sc.copies.push_back(c); sc.varied.push_back(0); sc.moves.push_back({0, 0});
      sc.colors.push_back({float(U(rng)), float(U(rng)), float(U(rng)), float(.3 + U(rng) * .6)});
    }
    const Out on = paint(commands(sc), false, true), oracle = paint(commands(sc), true, true), off = paint(commands(sc), false, false);
    const int id = 1000 + t;
    require(on.status == s::Status::ok && off.status == s::Status::ok && oracle.status == s::Status::ok, "ventana: no se pinta", id);
    if (on.status != s::Status::ok) continue;
    require(on.pixels == off.pixels, "ventana: bytes distintos con y sin reutilizacion", id);
    require(on.pixels == oracle.pixels, "ventana: bytes distintos entre tramos y oraculo", id);
    require(on.evaluations == on.charged && off.evaluations == off.charged && oracle.evaluations == oracle.charged,
            "ventana: evaluaciones hechas distintas de las cobradas", id);
    require(on.evaluations < off.evaluations, "ventana: la copia identica no reutiliza", id);
    // La copia identica se ahorra exactamente las evaluaciones de una base sola;
    // la variante hace las suyas.
    Scene alone = sc; alone.copies = {b}; alone.colors = {sc.colors[0]}; alone.varied = {0}; alone.moves = {{0, 0}};
    Scene valone = alone; valone.copies = {v};
    const Out pb = paint(commands(alone), false, false), pv = paint(commands(valone), false, false);
    require(on.evaluations + pb.evaluations == off.evaluations, "ventana: la variante usa tablas ajenas", id);
    // La variante cambia algo dentro de la ventana (si no, la prueba no prueba nada).
    if (pb.pixels != pv.pixels) { ++checked; seen[kind] = true; }
  }
  kinds_seen = 0;
  for (bool k : seen) kinds_seen += k;
}

// Parte 6: lo que cobra una repeticion. Una copia sola y dos copias enteras sin
// recorte: la segunda solo hace los terminos de cada pixel de zona y una
// busqueda por pixel de arco, y eso es exactamente lo que se le cobra.
void repeat_charge(std::mt19937& rng, int& checked) {
  std::uniform_real_distribution<double> U(0, 1);
  for (int t = 0; t < 160; ++t) {
    Scene one = random_scene(rng);
    Card b = one.base;
    b.blur = q4(1 + U(rng) * 7);
    const double margin = 4 * b.blur / 2 + std::abs(b.spread) + 14;
    b.l = q4(margin + U(rng) * 6); b.t = q4(margin + U(rng) * 6);
    b.w = std::min(b.w, 70.0); b.h = std::min(b.h, 60.0);
    for (int k = 0; k < 4; ++k) { b.rx[k] = std::min(b.rx[k], b.w / 2); b.ry[k] = std::min(b.ry[k], b.h / 2); }
    one.base = b; one.clip = false;
    one.copies = {b}; one.varied = {0}; one.moves = {{0, 0}}; one.colors.resize(1);
    Scene two = one;
    const int dx = int(b.w + 4 * b.blur / 2 + std::abs(b.spread) + 20 + U(rng) * 10), dy = int(U(rng) * 20);
    Card c = b; c.l += dx; c.t += dy;
    two.copies.push_back(c); two.varied.push_back(0); two.moves.push_back({dx, dy}); two.colors.push_back(one.colors[0]);
    const double reach = 4 * b.blur / 2 + std::abs(b.spread) + 7;
    if (c.l + c.w + std::max(0.0, b.ox) + reach > W || c.t + c.h + std::max(0.0, b.oy) + reach > H ||
        b.l + std::min(0.0, b.ox) - reach < 0 || b.t + std::min(0.0, b.oy) - reach < 0) continue;
    const Out a = paint(commands(one), false, true), p2 = paint(commands(two), false, true);
    const int id = 2000 + t;
    if (a.status != s::Status::ok) { require(p2.status == a.status, "repeticion: estado distinto", id); continue; }
    require(p2.status == s::Status::ok, "repeticion: dos copias no se pintan", id);
    require(p2.evaluations == a.evaluations, "repeticion: la segunda copia evalua", id);
    require(p2.terms_done > a.terms_done, "repeticion: la segunda copia no hace terminos", id);
    require(p2.terms_charged - a.terms_charged == p2.terms_done - a.terms_done, "repeticion: cobro distinto de lo hecho", id);
    ++checked;
  }
}
}  // namespace

int main() {
  std::mt19937 rng(20261220);
  int reused = 0, eligible = 0, scenes = 0, refused = 0;
  unsigned long long saved = 0, total = 0;
  for (int t = 0; t < 260; ++t) {
    const Scene sc = random_scene(rng);
    const Out on = paint(commands(sc), false, true), oracle = paint(commands(sc), true, true), off = paint(commands(sc), false, false);
    if (on.status != s::Status::ok) {
      require(off.status == on.status && oracle.status == on.status, "estado distinto entre modos", t);
      ++refused; continue;
    }
    ++scenes;
    require(on.pixels == off.pixels, "bytes distintos con y sin reutilizacion", t);
    require(on.pixels == oracle.pixels, "bytes distintos entre tramos y oraculo", t);
    require(on.work == oracle.work, "trabajo distinto entre tramos y oraculo", t);
    require(on.evaluations == on.charged, "evaluaciones hechas distintas de las cobradas (con reutilizacion)", t);
    require(oracle.evaluations == oracle.charged, "evaluaciones hechas distintas de las cobradas (oraculo)", t);
    require(off.evaluations == off.charged, "evaluaciones hechas distintas de las cobradas (sin reutilizacion)", t);
    require(on.evaluations <= off.evaluations, "la reutilizacion hace mas evaluaciones", t);
    require(on.terms_charged >= on.terms_done && off.terms_charged >= off.terms_done && oracle.terms_charged >= oracle.terms_done,
            "terminos hechos por encima de los cobrados", t);
    // Dos copias enteras en el cuadro, sin recorte: la segunda reutiliza.
    const Card& b = sc.base;
    const double reach = 4 * b.blur / 2 + std::abs(b.spread) + 7;
    int whole = 0;
    for (std::size_t i = 0; i < sc.moves.size(); ++i) {
      if (sc.varied[i]) continue;
      const auto& m = sc.moves[i];
      const double l = b.l + m.first + std::min(0.0, b.ox) - reach, t2 = b.t + m.second + std::min(0.0, b.oy) - reach;
      const double r = b.l + b.w + m.first + std::max(0.0, b.ox) + reach, bb = b.t + b.h + m.second + std::max(0.0, b.oy) + reach;
      if (l >= 0 && t2 >= 0 && r <= W && bb <= H) ++whole;
    }
    if (!sc.clip && b.blur > 0 && whole >= 2) {
      ++eligible;
      require(on.evaluations < off.evaluations, "dos copias enteras sin recorte y ninguna reutilizacion", t);
    }
    if (on.evaluations < off.evaluations) { ++reused; saved += off.evaluations - on.evaluations; }
    total += off.evaluations;
  }
  require(scenes >= 200, "pocas escenas pintadas");
  require(eligible >= 20, "pocas escenas con copias enteras sin recorte");
  require(reused >= 40, "pocas escenas con reutilizacion");
  int window_checked = 0, kinds = 0, repeat_checked = 0;
  window_scenes(rng, window_checked, kinds);
  require(window_checked >= 150 && kinds == 5, "ventana: pocas variantes que cambien la ventana");
  repeat_charge(rng, repeat_checked);
  require(repeat_checked >= 60, "repeticion: pocos casos comprobados");
  double worst = 0; unsigned long long flips = 0, pixels = 0;
  for (int t = 0; t < 300; ++t) local_tables(rng, worst, flips, pixels);
  require(pixels > 100000, "pocos pixeles comparados en tablas locales");
  std::printf("sombras repetidas: %d escenas pintadas (%d rechazadas), %d con reutilizacion, %d con copias enteras sin recorte; "
              "evaluaciones %llu sin reutilizar, %llu ahorradas\n", scenes, refused, reused, eligible, total, saved);
  std::printf("ventana rectangular: %d escenas cuya variante cambia la ventana; cobro de una repeticion: %d casos\n", window_checked, repeat_checked);
  std::printf("tablas locales frente a absolutas: %llu pixeles, mayor diferencia %.3g, %llu bytes distintos\n", pixels, worst, flips);
  if (failures) return 1;
  std::puts("ok");
  return 0;
}
