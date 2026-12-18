// Render propio, T4.2, duodecimo paso: pixeles de degradado en las cajas de
// esquina de una figura o de un recorte redondeado. Un pixel entero dentro de
// la curva (box_within) ya no pasa por las 256 muestras: si ninguna parada cae
// dentro de el, usa la muestra del centro como cualquier pixel interior (en el
// cobro, en el oraculo y en los tramos), y si una parada cae dentro, los tramos
// suman las mismas 256 muestras sin probar cada una contra la figura (el
// oraculo las sigue probando todas). Esta prueba fija:
//  1. que box_within no miente: en figuras al azar (radio uniforme, radios por
//     esquina y elipticos, uno o dos niveles de recorte) y cajas al azar cerca
//     de las esquinas, siempre que afirma que la caja esta dentro, las 256
//     muestras de la rejilla 16x16 pasan clip_contains; y que lo afirma en
//     bastantes cajas de esquina (si no, la prueba no probaria nada);
//  2. que en escenas al azar (degradados horizontales, verticales y oblicuos,
//     paradas duras, opacidad, rectangulos fraccionarios, radios uniformes y
//     elipticos, recortes redondeados anidados) el cuadro sale con los mismos
//     bytes con el atajo y sin el (gradient_no_whole), con tramos y con oraculo;
//  3. que tramos y oraculo cobran lo mismo en cada tipo de coste, con el atajo y
//     sin el, y que el atajo solo pasa pixeles de borde a interiores (la suma no
//     cambia) en al menos 150 escenas;
//  4. que los tramos nunca evaluan mas muestras de degradado que el oraculo, y
//     exactamente las mismas cuando todos los degradados son oblicuos (ahi no
//     hay muestras compartidas por fila o columna); con el atajo, el oraculo
//     evalua menos que sin el en las escenas con pixeles de esquina enteros.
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
namespace k = aether::rendering::software::render_kernel;

namespace {
int failures = 0;
void require(bool ok, const char* what, int t = -1) {
  if (!ok) { std::fprintf(stderr, "FAIL caso %d: %s\n", t, what); ++failures; }
}
constexpr int W = 256, H = 192;
double q4(double v) { return std::round(v * 4) / 4; }

// Radios que caben (la regla de CSS ya aplicada): uniformes o por esquina.
void radii(std::mt19937& rng, double w, double h, bool elliptic, double rx[4], double ry[4]) {
  std::uniform_real_distribution<double> U(0, 1);
  if (!elliptic) {
    const double r = q4(U(rng) * std::min(w, h) / 2);
    for (int i = 0; i < 4; ++i) rx[i] = ry[i] = r;
    return;
  }
  for (int i = 0; i < 4; ++i) {
    rx[i] = U(rng) < .15 ? 0 : q4(U(rng) * w / 2);
    ry[i] = U(rng) < .15 ? 0 : q4(U(rng) * h / 2);
    if (rx[i] == 0 || ry[i] == 0) rx[i] = ry[i] = 0;
  }
}
aether_corner_radii pr(const double rx[4], const double ry[4]) {
  return {float(rx[0]), float(ry[0]), float(rx[1]), float(ry[1]), float(rx[2]), float(ry[2]), float(rx[3]), float(ry[3])};
}

// 1. box_within frente a las 256 muestras.
void containment() {
  std::mt19937 rng(20261217);
  std::uniform_real_distribution<double> U(0, 1);
  std::uint64_t claimed = 0, corner_claimed = 0, corner_boxes = 0, lies = 0;
  for (int t = 0; t < 4000; ++t) {
    k::CurvedClip levels[2];
    const int depth = U(rng) < .3 ? 2 : 1;
    for (int d = 0; d < depth; ++d) {
      const double w = q4(12 + U(rng) * 80), h = q4(12 + U(rng) * 60);
      const double l = q4(U(rng) * 40) + (d ? U(rng) * 20 : 0), tp = q4(U(rng) * 40) + (d ? U(rng) * 20 : 0);
      k::CurvedClip& c = levels[d];
      c.original = {l, tp, l + w, tp + h};
      double rx[4], ry[4];
      const bool elliptic = U(rng) < .5;
      radii(rng, w, h, elliptic, rx, ry);
      if (!elliptic) c.radius = rx[0];
      else { c.elliptic = true; for (int i = 0; i < 4; ++i) { c.corners.x[i] = rx[i]; c.corners.y[i] = ry[i]; } }
      c.outer = d ? &levels[0] : nullptr;
    }
    const k::CurvedClip& c = levels[depth - 1];
    for (int b = 0; b < 40; ++b) {
      // Cajas cerca de una esquina del nivel interior: entera o fraccionaria.
      const int corner = int(U(rng) * 4);
      const double cx = (corner == 0 || corner == 3) ? c.original.l : c.original.r;
      const double cy = (corner < 2) ? c.original.t : c.original.b;
      const double span = 24;
      const double x = std::floor(cx + (U(rng) - .5) * span) + (U(rng) < .3 ? U(rng) : 0);
      const double y = std::floor(cy + (U(rng) - .5) * span) + (U(rng) < .3 ? U(rng) : 0);
      const double bw = U(rng) < .7 ? 1 : .02 + U(rng), bh = U(rng) < .7 ? 1 : .02 + U(rng);
      const k::Rect box{x, y, x + bw, y + bh};
      const bool near_corner = !k::central(box, c);
      if (near_corner) ++corner_boxes;
      if (!k::box_within(c, box)) continue;
      ++claimed; if (near_corner) ++corner_claimed;
      for (int sy = 0; sy < 16; ++sy) for (int sx = 0; sx < 16; ++sx) {
        const double px = box.l + (sx + .5) * (box.r - box.l) / 16, py = box.t + (sy + .5) * (box.b - box.t) / 16;
        if (!k::clip_contains(c, px, py)) { ++lies; sx = sy = 16; }
      }
    }
  }
  std::printf("box_within: %llu cajas afirmadas (%llu de %llu en zona de esquina), %llu con alguna muestra fuera\n",
              (unsigned long long)claimed, (unsigned long long)corner_claimed, (unsigned long long)corner_boxes,
              (unsigned long long)lies);
  require(lies == 0, "box_within afirma una caja con muestras fuera");
  require(corner_claimed >= 5000, "pocas cajas de esquina afirmadas");
}

struct Out { std::vector<std::uint8_t> pixels; s::Status status{}; std::uint64_t work{}, samples{}; std::array<std::uint64_t, unsigned(s::CostKind::count)> cost{}; };
Out paint(const std::vector<p::Command>& cmds, bool reference, bool whole) {
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  auto prepared = p::prepare(p::Snapshot{cmds});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { std::fprintf(stderr, "FAIL prepare\n"); std::exit(1); }
  k::gradient_no_whole = !whole;
  k::gradient_samples = 0;
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  k::gradient_no_whole = false;
  Out out; out.status = r.status; out.work = r.pixel_budget; out.samples = k::gradient_samples;
  for (unsigned i = 0; i < unsigned(s::CostKind::count); ++i) out.cost[i] = r.cost[s::CostKind(i)];
  if (r.status != s::Status::ok) return out;
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
  out.pixels.assign(view.begin(), view.end());
  return out;
}

bool all_oblique = true;
std::vector<p::Command> random_scene(std::mt19937& rng) {
  all_oblique = true;
  std::uniform_real_distribution<double> U(0, 1);
  std::vector<p::Command> c{p::Fill{{0, 0, float(W), float(H)}, {}, {1, 1, 1, 1}}};
  const int clips = U(rng) < .45 ? 0 : (U(rng) < .7 ? 1 : 2);
  for (int d = 0; d < clips; ++d) {
    const double w = q4(60 + U(rng) * 150), h = q4(50 + U(rng) * 120);
    const double l = q4(U(rng) * (W - w)), t = q4(U(rng) * (H - h));
    double rx[4], ry[4];
    radii(rng, w, h, U(rng) < .5, rx, ry);
    c.push_back(p::PushClip{{float(l), float(t), float(w), float(h)}, pr(rx, ry)});
  }
  const int fills = 1 + int(U(rng) * 3);
  for (int i = 0; i < fills; ++i) {
    p::LinearGradientFill g{};
    const double w = U(rng) < .5 ? std::round(20 + U(rng) * 140) : q4(20 + U(rng) * 140);
    const double h = U(rng) < .5 ? std::round(16 + U(rng) * 110) : q4(16 + U(rng) * 110);
    const double l = U(rng) < .6 ? std::round(U(rng) * (W - w)) : q4(U(rng) * (W - w));
    const double t = U(rng) < .6 ? std::round(U(rng) * (H - h)) : q4(U(rng) * (H - h));
    g.rect = {float(l), float(t), float(w), float(h)};
    g.gradient_rect = g.rect;
    double rx[4], ry[4];
    radii(rng, w, h, U(rng) < .5, rx, ry);
    g.radii = pr(rx, ry);
    const double kind = U(rng);
    if (kind < .25) { g.direction_x = U(rng) < .5 ? 1 : -1; g.direction_y = 0; }
    else if (kind < .45) { g.direction_x = 0; g.direction_y = U(rng) < .5 ? 1 : -1; }
    else { const double a = U(rng) * 6.283185307179586; g.direction_x = float(std::cos(a)); g.direction_y = float(std::sin(a)); }
    if (g.direction_x == 0 || g.direction_y == 0) all_oblique = false;
    g.opacity = U(rng) < .7 ? 1.0f : float(.3 + U(rng) * .7);
    const int n = 2 + int(U(rng) * 3);
    std::vector<float> offsets{0, 1};
    for (int s2 = 2; s2 < n; ++s2) offsets.push_back(float(U(rng)));
    if (U(rng) < .3) offsets.push_back(offsets.back());  // parada dura
    std::sort(offsets.begin(), offsets.end());
    for (float o : offsets)
      g.stops.push_back(p::GradientStop{o, p::Color{float(U(rng)), float(U(rng)), float(U(rng)), U(rng) < .7 ? 1.0f : float(.2 + U(rng) * .8)}});
    c.push_back(std::move(g));
  }
  for (int d = 0; d < clips; ++d) c.push_back(p::PopClip{});
  return c;
}

void scenes() {
  std::mt19937 rng(17122026);
  int painted = 0, refused = 0, moved = 0, oblique = 0;
  std::uint64_t saved = 0, moved_pixels = 0, edge_before = 0, edge_after = 0, compared = 0;
  const unsigned gp = unsigned(s::CostKind::gradient_pixels), ge = unsigned(s::CostKind::gradient_edge_pixels);
  for (int t = 0; t < 400; ++t) {
    const auto cmds = random_scene(rng);
    const Out on = paint(cmds, false, true), on_ref = paint(cmds, true, true);
    const Out off = paint(cmds, false, false), off_ref = paint(cmds, true, false);
    require(on.status == on_ref.status && off.status == off_ref.status, "estado distinto entre tramos y oraculo", t);
    if (on.status != s::Status::ok || off.status != s::Status::ok) { ++refused; continue; }
    ++painted;
    require(on.pixels == on_ref.pixels, "tramos y oraculo distintos con el atajo", t);
    require(off.pixels == off_ref.pixels, "tramos y oraculo distintos sin el atajo", t);
    require(on.pixels == off.pixels, "el atajo cambia bytes", t);
    compared += on.pixels.size();
    require(on.cost == on_ref.cost, "tramos y oraculo cobran distinto con el atajo", t);
    require(off.cost == off_ref.cost, "tramos y oraculo cobran distinto sin el atajo", t);
    require(on.cost[gp] + on.cost[ge] == off.cost[gp] + off.cost[ge], "el atajo cambia el total de pixeles de degradado", t);
    require(on.cost[ge] <= off.cost[ge], "el atajo anade pixeles de borde", t);
    for (unsigned i = 0; i < unsigned(s::CostKind::count); ++i)
      if (i != gp && i != ge) require(on.cost[i] == off.cost[i], "el atajo cambia otro coste", t);
    require(on.samples <= on_ref.samples && off.samples <= off_ref.samples, "los tramos evaluan mas muestras que el oraculo", t);
    if (all_oblique) {
      ++oblique;
      require(on.samples == on_ref.samples && off.samples == off_ref.samples, "oblicuo: tramos y oraculo evaluan distinto", t);
    }
    if (on.cost[ge] < off.cost[ge]) {
      ++moved; moved_pixels += off.cost[ge] - on.cost[ge];
      require(on_ref.samples < off_ref.samples, "el atajo no ahorra muestras en el oraculo", t);
      saved += off_ref.samples - on_ref.samples;
    }
    edge_before += off.cost[ge]; edge_after += on.cost[ge];
  }
  std::printf("%d escenas pintadas (%d rechazadas), %llu bytes comparados; %d con pixeles de esquina enteros "
              "(%llu pixeles); pixeles de borde %llu sin el atajo, %llu con el\n",
              painted, refused, (unsigned long long)compared, moved, (unsigned long long)moved_pixels,
              (unsigned long long)edge_before, (unsigned long long)edge_after);
  std::printf("%d escenas solo con degradados oblicuos; muestras ahorradas por el atajo en el oraculo: %llu\n", oblique, (unsigned long long)saved);
  require(painted >= 300, "pocas escenas pintadas");
  require(oblique >= 60, "pocas escenas oblicuas");
  require(moved >= 150, "pocas escenas usan el atajo");
}
}  // namespace

int main() {
  containment();
  scenes();
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::printf("ok\n");
  return 0;
}
