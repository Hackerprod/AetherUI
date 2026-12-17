// Render propio, T4.2 decimotercer paso: cortes de trazo por esquina en los
// lados discontinuos con radios (rounded_dash.h). Esta prueba fija:
//  1. que rounded_dash::dash (con cortes) da lo mismo que dash_exact (la regla
//     de siempre, arcotangente e integral) en muestras densas de las cajas de
//     esquina y en muestras puestas a 0, 0,5, 0,99, 1,01, 2, 10 y 1000
//     margenes de cada corte, con radios de 0,5 a 300 px, elipses alargadas
//     hasta un millon a 1 (ahi la esquina va sin cortes) y lados mas gruesos
//     que el radio;
//  2. que box_decided solo afirma cajas de pixel cuyas 256 muestras resuelven
//     los cortes en el mismo intervalo, igual que la regla exacta; asi, toda
//     muestra que va a la regla exacta cae en un pixel que ArcCharge::exact
//     cobra como evaluacion de arco; y (decimocuarto paso) que box_state,
//     con las muestras extremas de la caja, solo afirma encendido o apagado
//     cuando la regla exacta da ese estado a las 256 muestras, tambien en
//     cajas a caballo del final del tramo recto;
//  3. que pintar con y sin cortes (no_cuts), por tramos y por el oraculo, da
//     los mismos bytes, que dash_cut_pixels es la suma de ArcCharge y que
//     dash_arc_pixels con cortes no pasa de la de sin cortes; tambien con el
//     grupo trasladado una fraccion de pixel (desplazamiento del pintado);
//  4. que la mayor parte de las muestras de esquina se resuelve con los cortes
//     (si no, el atajo no serviria) y que hay esquinas con y sin cortes.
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
void require(bool ok, const char* what, int t = -1) {
  if (!ok) { if (failures < 20) std::fprintf(stderr, "FAIL caso %d: %s\n", t, what); ++failures; }
}
constexpr int W = 360, H = 300;

struct Spec { double l, t, w, h; double th[4]; double rx[4], ry[4]; int style[4]; };
p::BorderGroup group(const Spec& c) {
  p::BorderGroup g{};
  g.outer = {float(c.l), float(c.t), float(c.w), float(c.h)};
  g.inner = {float(c.l + c.th[3]), float(c.t + c.th[0]), float(c.w - c.th[1] - c.th[3]), float(c.h - c.th[0] - c.th[2])};
  g.outer_radii = {float(c.rx[0]), float(c.ry[0]), float(c.rx[1]), float(c.ry[1]), float(c.rx[2]), float(c.ry[2]), float(c.rx[3]), float(c.ry[3])};
  const double ix[4] = {std::max(0.0, c.rx[0] - c.th[3]), std::max(0.0, c.rx[1] - c.th[1]), std::max(0.0, c.rx[2] - c.th[1]), std::max(0.0, c.rx[3] - c.th[3])};
  const double iy[4] = {std::max(0.0, c.ry[0] - c.th[0]), std::max(0.0, c.ry[1] - c.th[0]), std::max(0.0, c.ry[2] - c.th[2]), std::max(0.0, c.ry[3] - c.th[2])};
  g.inner_radii = {float(ix[0]), float(iy[0]), float(ix[1]), float(iy[1]), float(ix[2]), float(iy[2]), float(ix[3]), float(iy[3])};
  const p::Color colors[4] = {{.9f, .2f, .1f, 1}, {.1f, .7f, .3f, 1}, {.2f, .3f, .9f, 1}, {.8f, .7f, .1f, 1}};
  for (int k = 0; k < 4; ++k) g.sides[std::size_t(k)] = {c.th[k] > 0, std::uint32_t(c.style[k]), colors[k]};
  return g;
}
Spec random_spec(std::mt19937& rng) {
  std::uniform_real_distribution<double> U(0, 1);
  Spec c{};
  c.l = 2 + U(rng) * 20; c.t = 2 + U(rng) * 20;
  c.w = 40 + U(rng) * (W - 30 - c.l - 40); c.h = 40 + U(rng) * (H - 30 - c.t - 40);
  for (int s = 0; s < 4; ++s) {
    const double r = U(rng);
    c.th[s] = r < .08 ? 0 : r < .7 ? .5 + U(rng) * 5 : 2 + U(rng) * 30;
    c.style[s] = U(rng) < .8 ? AETHER_BORDER_STYLE_DASHED : AETHER_BORDER_STYLE_SOLID;
  }
  if (c.th[0] == 0 && c.th[1] == 0 && c.th[2] == 0 && c.th[3] == 0) c.th[0] = 3;
  for (int k = 0; k < 4; ++k) {
    const double r = U(rng);
    if (r < .08) { c.rx[k] = c.ry[k] = 0; continue; }
    const double base = r < .2 ? .5 + U(rng) * 3 : r < .9 ? 3 + U(rng) * 60 : 60 + U(rng) * 240;
    const double e = U(rng);
    c.rx[k] = base; c.ry[k] = e < .45 ? base : e < .75 ? base * (.3 + U(rng) * 1.5) : e < .92 ? base * (.02 + U(rng) * .15) : e < .97 ? base * .001 : base * 1e-6;
    if (U(rng) < .3) std::swap(c.rx[k], c.ry[k]);
  }
  const double fx = std::min({1.0, c.w / (c.rx[0] + c.rx[1] + 1e-9), c.w / (c.rx[3] + c.rx[2] + 1e-9)});
  const double fy = std::min({1.0, c.h / (c.ry[0] + c.ry[3] + 1e-9), c.h / (c.ry[1] + c.ry[2] + 1e-9)});
  for (int k = 0; k < 4; ++k) { c.rx[k] *= fx; c.ry[k] *= fy; }
  // En float, como los guarda el grupo.
  for (int k = 0; k < 4; ++k) { c.rx[k] = double(float(c.rx[k])); c.ry[k] = double(float(c.ry[k])); }
  return c;
}

struct Out { std::vector<std::uint8_t> pixels; std::uint64_t arc{}, cut{}, evaluations{}; s::Status status{}; };
Out paint(const p::BorderGroup& g, bool reference, bool cuts, float dx = 0, float dy = 0) {
  d::no_cuts = !cuts;
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  std::vector<p::Command> commands{g};
  if (dx != 0 || dy != 0) commands = {p::PushTransform{{1, 0, 0, 1, dx, dy}}, g, p::PopTransform{}};
  auto prepared = p::prepare(p::Snapshot{commands});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { std::fprintf(stderr, "FAIL prepare\n"); std::exit(1); }
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  d::no_cuts = false;
  Out out; out.status = r.status; out.arc = r.cost[s::CostKind::dash_arc_pixels]; out.cut = r.cost[s::CostKind::dash_cut_pixels];
  out.evaluations = r.cost[s::CostKind::dash_cut_evaluations];
  if (r.status != s::Status::ok) return out;
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
  out.pixels.assign(view.begin(), view.end());
  return out;
}

constexpr int start_corner[4] = {0, 1, 3, 0}, end_corner[4] = {1, 2, 2, 3};
// La muestra (x, y) usa los cortes de la esquina inicial (1), final (2) o ninguno (0).
int role(const d::Geometry& geo, int s, double x, double y) {
  const auto& side = geo.sides[std::size_t(s)];
  const double coord = s % 2 == 0 ? x : y;
  if (geo.corners[std::size_t(start_corner[s])].round && coord < side.straight_start) return 1;
  if (geo.corners[std::size_t(end_corner[s])].round && coord > side.straight_end) return 2;
  return 0;
}
}  // namespace

int main() {
  std::mt19937 rng(20261217);
  std::uint64_t samples = 0, corner_samples = 0, decided = 0, near = 0, near_decided = 0;
  std::uint64_t boxes = 0, boxes_decided = 0, roles_with = 0, roles_without = 0;
  std::uint64_t checked_pixels = 0, needed_pixels = 0;
  std::uint64_t state_boxes = 0, state_on = 0, state_off = 0, translated = 0;
  std::uint64_t painted = 0, refused = 0, only_with = 0, total_evaluations = 0, arc_with = 0, arc_without = 0, compared = 0;
  const double offsets[] = {0, .5, .75, .99, 1.01, 2, 10, 1000};
  const double radii[] = {.05, .3, .7, .98, 1, 1.02, 1.3};
  for (int t = 0; t < 360; ++t) {
    const Spec c = random_spec(rng);
    const auto g = group(c);
    const auto geo = d::make(g);
    for (int s = 0; s < 4; ++s) {
      if (!(g.sides[std::size_t(s)].present && g.sides[std::size_t(s)].style == AETHER_BORDER_STYLE_DASHED)) {
        // Solo los lados discontinuos llaman a dash: los demas no buscan cortes.
        require(geo.sides[std::size_t(s)].start_cuts.n < 0 && geo.sides[std::size_t(s)].end_cuts.n < 0, "sin cortes en lados no discontinuos", t);
        continue;
      }
      for (int which = 1; which <= 2; ++which) {
        const auto& corner = geo.corners[std::size_t(which == 1 ? start_corner[s] : end_corner[s])];
        if (!corner.round) continue;
        const auto& cuts = which == 1 ? geo.sides[std::size_t(s)].start_cuts : geo.sides[std::size_t(s)].end_cuts;
        (cuts.n >= 0 ? roles_with : roles_without) += 1;
        // 1a. Malla densa de la caja de esquina, alargada hasta el grosor y un poco
        // mas alla del centro (muestras de q negativo).
        const double ext_x = std::max(corner.rx, double(c.th[s % 2 == 0 ? 3 : 1])) + 1;
        const double ext_y = std::max(corner.ry, double(c.th[s % 2 == 0 ? 0 : 2])) + 1;
        const double x0 = corner.cx - corner.sx * 2, x1 = corner.cx + corner.sx * ext_x;
        const double y0 = corner.cy - corner.sy * 2, y1 = corner.cy + corner.sy * ext_y;
        constexpr int N = 96;
        for (int j = 0; j <= N; ++j) for (int i = 0; i <= N; ++i) {
          const double x = x0 + (x1 - x0) * (i + .37) / N, y = y0 + (y1 - y0) * (j + .61) / N;
          ++samples;
          const bool got = d::dash(geo, s, x, y), want = d::dash_exact(geo, s, x, y);
          require(got == want, "dash con cortes = regla exacta (malla)", t);
          if (role(geo, s, x, y) == which) {
            ++corner_samples;
            if (d::cut(cuts, corner, x, y) >= 0) ++decided;
          }
        }
        // 1b. Junto a cada corte.
        for (int i = 0; i < std::max(cuts.n, 0); ++i) {
          const double beta = std::atan2(cuts.s[std::size_t(i)], cuts.c[std::size_t(i)]);
          for (double o : offsets) for (int sign : {-1, 1}) for (double rho : radii) {
            const double a = beta + sign * o * cuts.margin;
            const double x = corner.cx + corner.sx * corner.rx * rho * std::cos(a), y = corner.cy + corner.sy * corner.ry * rho * std::sin(a);
            if (role(geo, s, x, y) != which) continue;
            ++near;
            require(d::dash(geo, s, x, y) == d::dash_exact(geo, s, x, y), "dash con cortes = regla exacta (junto a un corte)", t);
            const int r = d::cut(cuts, corner, x, y);
            if (r >= 0) ++near_decided;
            if (o < .99 && rho > .01) require(r < 0, "a menos de un margen de un corte va a la regla exacta", t);
          }
        }
        // 2. Cajas de pixel al azar en la caja de esquina, y las que tocan cada corte.
        if (cuts.n < 0) continue;
        std::uniform_real_distribution<double> U(0, 1);
        std::vector<std::pair<double, double>> origins;
        for (int k = 0; k < 400; ++k) origins.push_back({x0 + (x1 - x0) * U(rng) - .5, y0 + (y1 - y0) * U(rng) - .5});
        for (int i = 0; i < cuts.n; ++i) for (double rho : {.3, .8, 1.0}) {
          const double a = std::atan2(cuts.s[std::size_t(i)], cuts.c[std::size_t(i)]);
          const double x = corner.cx + corner.sx * corner.rx * rho * std::cos(a), y = corner.cy + corner.sy * corner.ry * rho * std::sin(a);
          for (double fx : {-.9, -.5, -.02}) origins.push_back({x + fx, y - .5});
        }
        // Cajas a caballo del final del tramo recto (box_state debe negarse).
        {
          const auto& sd = geo.sides[std::size_t(s)];
          const double edge = which == 1 ? sd.straight_start : sd.straight_end;
          for (int k = 0; k < 40; ++k) {
            const double along = edge - .5 + (k % 8) / 8.0 - .4375, across = (s % 2 == 0 ? y0 + (y1 - y0) * U(rng) : x0 + (x1 - x0) * U(rng)) - .5;
            origins.push_back(s % 2 == 0 ? std::pair<double, double>{along, across} : std::pair<double, double>{across, along});
          }
        }
        for (auto [bx, by] : origins) {
          ++boxes;
          const bool ok = d::box_decided(cuts, corner, bx, by, bx + 1, by + 1);
          int state = -2; bool all = true, same = true;
          for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx) {
            const double x = bx + (sx + .5) / 16, y = by + (sy + .5) / 16;
            const int r = d::cut(cuts, corner, x, y);
            if (r < 0) { all = false; continue; }
            if (state == -2) state = r; else if (r != state) same = false;
            require(r == int(d::dash_exact(geo, s, x, y)) || role(geo, s, x, y) != which, "estado del corte = regla exacta", t);
          }
          if (ok) {
            ++boxes_decided;
            require(all && same, "box_decided solo afirma cajas resueltas por los cortes en un intervalo", t);
          }
          // box_state (decimocuarto paso): con las muestras extremas de la caja, el
          // estado que afirma es el de la regla exacta en las 256 muestras.
          ++state_boxes;
          const int st = d::box_state(geo, s, bx + .5 / 16, by + .5 / 16, bx + 15.5 / 16, by + 15.5 / 16);
          if (st >= 0) {
            (st ? state_on : state_off) += 1;
            bool agree = true;
            for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx)
              if (int(d::dash_exact(geo, s, bx + (sx + .5) / 16, by + (sy + .5) / 16)) != st) agree = false;
            require(agree, "box_state solo afirma un estado comun a las 256 muestras (regla exacta)", t);
          }
        }
      }
    }
    // 3. Pintado con y sin cortes, por tramos y por el oraculo.
    if (t % 3 != 0) continue;
    const auto a = paint(g, false, true), b = paint(g, true, true), e = paint(g, false, false), f = paint(g, true, false);
    // Sin cortes el cobro es mayor: un grupo puede pasar el tope solo sin ellos.
    require(a.status == b.status && e.status == f.status, "mismo estado por tramos y por el oraculo", t);
    require(a.status == e.status || (a.status == s::Status::ok && e.status == s::Status::limit_exceeded), "con cortes no se rechaza mas", t);
    if (a.status == s::Status::ok && e.status != s::Status::ok) { ++only_with; continue; }
    if (a.status != s::Status::ok) { ++refused; continue; }
    ++painted;
    require(a.pixels == b.pixels && a.pixels == e.pixels && a.pixels == f.pixels, "mismos bytes con y sin cortes, tramos y oraculo", t);
    compared += a.pixels.size() * 3;
    // Desplazado (traslacion fraccionaria): las cajas de esquina se deciden en
    // coordenadas del grupo, restando el desplazamiento.
    if (t % 6 == 0) {
      const float dx = t % 12 == 0 ? 3.37f : -1.61f, dy = t % 12 == 0 ? -2.29f : 4.73f;
      const auto ta = paint(g, false, true, dx, dy), te = paint(g, false, false, dx, dy), tf = paint(g, true, false, dx, dy);
      if (ta.status == s::Status::ok && te.status == s::Status::ok && tf.status == s::Status::ok) {
        ++translated;
        require(ta.pixels == te.pixels && ta.pixels == tf.pixels, "mismos bytes con y sin cortes con el grupo desplazado", t);
        compared += ta.pixels.size() * 2;
      }
    }
    std::uint64_t charge = 0, exact = 0;
    {
      const auto ac = d::arc_charge(g, {c.l, c.t, c.l + c.w, c.t + c.h},
                                    {c.l + c.th[3], c.t + c.th[0], c.l + c.w - c.th[1], c.t + c.h - c.th[2]});
      charge = ac.count({0, 0, double(W), double(H)});
      const auto per = ac.exact(geo, {0, 0, double(W), double(H)}, 0, 0);
      exact = per[0] + per[1] + per[2] + per[3];
      // Cobro suficiente, pixel a pixel y con los cortes elegidos aqui: si una
      // de las 256 muestras de un pixel cobrado por la esquina k no queda
      // resuelta por los cortes de esa esquina en uno de sus lados
      // discontinuos, ArcCharge::exact cobra ese pixel a la esquina k.
      for (long y = 0; y < H; ++y)
        for (long x = 0; x < W; ++x)
          for (int k = 0; k < 4; ++k) {
            if (!ac.hits(x, y, 1u << k)) continue;
            bool needs = false;
            for (const int side : {k < 2 ? 0 : 2, (k == 0 || k == 3) ? 3 : 1}) {
              const bool dashed = side % 2 == 0 ? ac.horizontal[k] : ac.vertical[k];
              if (!dashed) continue;
              const auto& sd = geo.sides[std::size_t(side)];
              const d::Cuts& own = start_corner[side] == k ? sd.start_cuts : sd.end_cuts;
              for (int i = 0; i < 256 && !needs; ++i)
                needs = d::cut(own, geo.corners[std::size_t(k)], double(x) + (i % 16 + .5) / 16, double(y) + (i / 16 + .5) / 16) < 0;
            }
            ++checked_pixels;
            if (!needs) continue;
            ++needed_pixels;
            const auto one = ac.exact(geo, {double(x), double(y), double(x + 1), double(y + 1)}, 0, 0);
            require(one[std::size_t(k)] == 1, "un pixel con una muestra sin resolver por los cortes de su esquina se cobra", t);
          }
    }
    // Evaluaciones de arc al buscar los cortes: 64 por corte (biseccion) y una
    // por intervalo (su estado), en cada lado discontinuo con cortes.
    std::uint64_t evaluations = 0;
    for (int s2 = 0; s2 < 4; ++s2)
      for (const auto* k : {&geo.sides[std::size_t(s2)].start_cuts, &geo.sides[std::size_t(s2)].end_cuts})
        if (k->n >= 0) evaluations += std::uint64_t(k->n) * 65 + 1;
    require(geo.evaluations == evaluations && a.evaluations == evaluations && e.evaluations == evaluations,
            "dash_cut_evaluations = 64 por corte mas una por intervalo", t);
    total_evaluations += evaluations;
    const bool any_round = c.rx[0] > 0 || c.rx[1] > 0 || c.rx[2] > 0 || c.rx[3] > 0;
    if (any_round) {
      require(a.cut == charge && e.cut == charge, "dash_cut_pixels = suma de ArcCharge", t);
      require(e.arc == charge, "sin cortes, dash_arc_pixels = suma de ArcCharge", t);
      require(a.arc <= e.arc && a.arc == b.arc, "con cortes, dash_arc_pixels no crece", t);
      require(a.arc == exact, "con cortes, dash_arc_pixels = ArcCharge::exact", t);
    }
    arc_with += a.arc; arc_without += e.arc;
  }
  std::printf("cortes de trazo: %llu muestras (%llu de esquina, %llu resueltas con cortes), %llu junto a un corte (%llu resueltas); "
              "%llu cajas de pixel (%llu afirmadas); %llu esquinas con cortes y %llu sin ellos; %d grupos pintados (%llu rechazados, %llu solo con cortes), "
              "%llu bytes comparados; pixeles de arco cobrados como regla exacta: %llu con cortes, %llu sin ellos\n",
              (unsigned long long)samples, (unsigned long long)corner_samples, (unsigned long long)decided, (unsigned long long)near,
              (unsigned long long)near_decided, (unsigned long long)boxes, (unsigned long long)boxes_decided,
              (unsigned long long)roles_with, (unsigned long long)roles_without, int(painted), (unsigned long long)refused, (unsigned long long)only_with,
              (unsigned long long)compared, (unsigned long long)arc_with, (unsigned long long)arc_without);
  require(corner_samples > 1000000 && decided * 100 >= corner_samples * 95, "la mayor parte de las muestras de esquina se resuelve con cortes");
  require(boxes_decided * 2 >= boxes && boxes_decided < boxes, "hay cajas afirmadas y cajas que no");
  require(roles_with >= 500 && roles_without >= 1, "hay esquinas con cortes y sin ellos");
  require(painted >= 80 && arc_with * 3 < arc_without, "los cortes quitan la mayor parte del cobro de arco");
  std::printf("cobro suficiente: %llu pixeles de esquina revisados, %llu con alguna muestra sin resolver\n", (unsigned long long)checked_pixels, (unsigned long long)needed_pixels);
  require(needed_pixels > 1000 && needed_pixels < checked_pixels, "el cobro suficiente revisa pixeles resueltos y sin resolver");
  std::printf("estado por caja: %llu cajas, %llu encendidas y %llu apagadas por los cortes\n", (unsigned long long)state_boxes,
              (unsigned long long)state_on, (unsigned long long)state_off);
  require(state_on > 1000 && state_off > 1000 && state_on + state_off < state_boxes, "box_state decide cajas encendidas, apagadas y deja otras");
  std::printf("grupos pintados desplazados: %llu\n", (unsigned long long)translated);
  require(translated > 10, "se pintan grupos desplazados");
  require(total_evaluations > 0, "se cobran evaluaciones de cortes");
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::printf("ok\n");
  return 0;
}
