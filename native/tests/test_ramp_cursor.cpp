// Render propio, T4.2, vigesimo paso: RampCursor evalua las muestras de un
// degradado oblicuo en los pixeles de borde de los tramos (gradient_edge_sums)
// con los mismos terminos y en el mismo orden que gradient_sample, pero con el
// eje calculado una vez, (x-cx)*dx por subcolumna, (y-cy)*dy por subfila y el
// tramo de la muestra anterior reutilizado cuando upper_bound daria el mismo.
// Esta prueba fija:
//  1. que RampCursor da los mismos bits que gradient_sample (memcmp de los
//     cuatro double) en degradados al azar: de 1 a 9 paradas, paradas duras y
//     repetidas, desplazamientos fuera de [0,1], direcciones casi axiales,
//     opacidad, rectangulos de degradado degenerados (t infinito o NaN), con
//     puntos en el orden de la rejilla de un pixel y en orden al azar; que con
//     paradas desordenadas o no finitas valid es falso; y que se ejercitan
//     tanto el tramo reutilizado como la busqueda;
//  2. que en escenas al azar (sobre todo oblicuas, con recortes redondeados y
//     rectangulos de degradado mayores que el relleno) el cuadro sale con los
//     mismos bytes con RampCursor y sin el, por tramos y por oraculo, que el
//     numero de muestras evaluadas no cambia, y que sin el ninguna muestra pasa
//     por RampCursor.
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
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


// 1. RampCursor frente a gradient_sample, bit a bit.
void unit() {
  std::mt19937 rng(20261218);
  std::uniform_real_distribution<double> U(0, 1);
  std::uint64_t compared = 0, invalid = 0, unsorted = 0, on_stop = 0;
  k::ramp_cursor_hits = k::ramp_cursor_misses = 0;
  for (int t = 0; t < 6000; ++t) {
    p::LinearGradientFill g{};
    const double a = U(rng) * 6.283185307179586;
    g.direction_x = float(std::cos(a)); g.direction_y = float(std::sin(a));
    if (t % 11 == 0) { g.direction_x = 1e-7f; g.direction_y = 1; }
    if (t % 13 == 0) { g.direction_x = -1; g.direction_y = -3e-6f; }
    g.opacity = t % 3 ? 1.0f : float(U(rng));
    const int n = 1 + int(U(rng) * 9);
    std::vector<float> offsets;
    for (int i = 0; i < n; ++i) offsets.push_back(float(U(rng) * 1.6 - .3));
    if (U(rng) < .4) offsets.push_back(offsets[std::size_t(U(rng) * offsets.size())]);
    if (U(rng) < .2) { offsets.push_back(offsets.back()); offsets.push_back(offsets.back()); }
    if (t % 2 == 0) offsets.push_back(.5f);  // parada justo en el centro del eje (t=.5 exacto)
    std::sort(offsets.begin(), offsets.end());
    const int bad = t % 50 == 7 ? 1 : (t % 50 == 19 ? 2 : (t % 50 == 33 ? 3 : 0));
    if (bad == 1 && offsets.size() > 1) std::swap(offsets.front(), offsets.back());
    if (bad == 2) offsets.back() = std::numeric_limits<float>::quiet_NaN();
    if (bad == 3) offsets.front() = -std::numeric_limits<float>::infinity();
    for (float o : offsets)
      g.stops.push_back(p::GradientStop{o, p::Color{float(U(rng)), float(U(rng)), float(U(rng)), U(rng) < .6 ? 1.0f : float(U(rng))}});
    const double l = U(rng) * 200 - 50, tp = U(rng) * 150 - 40;
    k::Rect r{l, tp, l + 1 + U(rng) * 250, tp + 1 + U(rng) * 180};
    if (t % 17 == 0) r.r = r.l;                       // ancho cero
    if (t % 29 == 0) { r.r = r.l; r.b = r.t; }       // longitud cero
    k::RampCursor<p::LinearGradientFill> ramp(g, r);
    const bool sorted = std::is_sorted(offsets.begin(), offsets.end());
    bool finite = true; for (float o : offsets) finite = finite && std::isfinite(o);
    require(ramp.valid == (sorted && finite), "valid no coincide con paradas finitas y ordenadas", t);
    if (!ramp.valid) { ++invalid; if (!sorted) ++unsorted; continue; }
    // Pixeles de la rejilla 16x16 (fila a fila), varias veces con el mismo cursor.
    for (int pix = 0; pix < 6; ++pix) {
      const double bx = std::floor(r.l + U(rng) * (r.r - r.l + 20) - 10) + (U(rng) < .3 ? U(rng) : 0);
      const double by = std::floor(r.t + U(rng) * (r.b - r.t + 20) - 10) + (U(rng) < .3 ? U(rng) : 0);
      const k::Rect b{bx, by, bx + (U(rng) < .8 ? 1 : .05 + U(rng)), by + (U(rng) < .8 ? 1 : .05 + U(rng))};
      double xt[16];
      for (int sx = 0; sx < 16; ++sx) xt[sx] = ramp.xterm(b.l + (sx + .5) * (b.r - b.l) / 16);
      for (int sy = 0; sy < 16; ++sy) {
        const double yt = ramp.yterm(b.t + (sy + .5) * (b.b - b.t) / 16);
        for (int sx = 0; sx < 16; ++sx) {
          const double px = b.l + (sx + .5) * (b.r - b.l) / 16, py = b.t + (sy + .5) * (b.b - b.t) / 16;
          double want[4], got[4];
          k::gradient_sample(g, r, px, py, want);
          ramp.sample(xt[sx], yt, got);
          ++compared;
          if (std::memcmp(want, got, sizeof want) != 0) { require(false, "RampCursor distinto de gradient_sample en la rejilla", t); sx = sy = 16; pix = 6; }
        }
      }
    }
    // t que cae justo en una parada: una muestra antes del centro (tramo de
    // abajo en el cursor) y luego el centro, donde t=.5 exacto; upper_bound pasa
    // al tramo siguiente y el cursor no puede reutilizar el de abajo.
    for (int i = 0; i < 4; ++i) {
      const double cx = (r.l + r.r) * .5, cy = (r.t + r.b) * .5, back = (i + 1) * 1e-3;
      const double qx[2] = {cx - back * g.direction_x, cx}, qy[2] = {cy - back * g.direction_y, cy};
      for (int j = 0; j < 2; ++j) {
        double want[4], got[4];
        k::gradient_sample(g, r, qx[j], qy[j], want);
        ramp.sample(ramp.xterm(qx[j]), ramp.yterm(qy[j]), got);
        ++compared; ++on_stop;
        if (std::memcmp(want, got, sizeof want) != 0) { require(false, "RampCursor distinto de gradient_sample con t en una parada", t); i = 4; break; }
      }
    }
    // Puntos al azar, sin orden.
    for (int i = 0; i < 200; ++i) {
      const double px = r.l - 40 + U(rng) * (r.r - r.l + 80), py = r.t - 40 + U(rng) * (r.b - r.t + 80);
      double want[4], got[4];
      k::gradient_sample(g, r, px, py, want);
      ramp.sample(ramp.xterm(px), ramp.yterm(py), got);
      ++compared;
      if (std::memcmp(want, got, sizeof want) != 0) { require(false, "RampCursor distinto de gradient_sample al azar", t); break; }
    }
  }
  std::printf("RampCursor: %llu muestras iguales bit a bit a gradient_sample; tramo reutilizado %llu, buscado %llu; "
              "%llu degradados sin cursor (%llu con paradas desordenadas); %llu muestras junto a una parada en el centro o sobre ella\n",
              (unsigned long long)compared, (unsigned long long)k::ramp_cursor_hits, (unsigned long long)k::ramp_cursor_misses,
              (unsigned long long)invalid, (unsigned long long)unsorted, (unsigned long long)on_stop);
  require(compared > 5000000, "pocas muestras comparadas");
  require(on_stop >= 20000, "pocas muestras sobre una parada");
  require(k::ramp_cursor_hits > 1000000 && k::ramp_cursor_misses > 100000, "no se ejercitan los dos caminos del tramo");
  require(invalid >= 300 && unsorted >= 100, "pocos degradados sin cursor");
}

struct Out { std::vector<std::uint8_t> pixels; s::Status status{}; std::uint64_t samples{}, hits{}, misses{}; };
Out paint(const std::vector<p::Command>& cmds, bool reference, bool cursor) {
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  auto prepared = p::prepare(p::Snapshot{cmds});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { std::fprintf(stderr, "FAIL prepare\n"); std::exit(1); }
  k::ramp_cursor_off = !cursor;
  k::gradient_samples = k::ramp_cursor_hits = k::ramp_cursor_misses = 0;
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  k::ramp_cursor_off = false;
  Out out; out.status = r.status; out.samples = k::gradient_samples; out.hits = k::ramp_cursor_hits; out.misses = k::ramp_cursor_misses;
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
    if (U(rng) < .3) g.gradient_rect = {float(l - U(rng) * 30), float(t - U(rng) * 30), float(w + U(rng) * 60), float(h + U(rng) * 60)};
    double rx[4], ry[4];
    radii(rng, w, h, U(rng) < .5, rx, ry);
    g.radii = pr(rx, ry);
    const double kind = U(rng);
    if (kind < .1) { g.direction_x = U(rng) < .5 ? 1 : -1; g.direction_y = 0; }
    else if (kind < .2) { g.direction_x = 0; g.direction_y = U(rng) < .5 ? 1 : -1; }
    else { const double a = U(rng) * 6.283185307179586; g.direction_x = float(std::cos(a)); g.direction_y = float(std::sin(a)); }
    if (g.direction_x == 0 || g.direction_y == 0) all_oblique = false;
    g.opacity = U(rng) < .7 ? 1.0f : float(.3 + U(rng) * .7);
    const int n = 2 + int(U(rng) * 6);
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


// 2. Escenas al azar con RampCursor y sin el.
void scenes() {
  std::mt19937 rng(18122026);
  int painted = 0, refused = 0;
  std::uint64_t compared = 0, by_cursor = 0;
  for (int t = 0; t < 400; ++t) {
    const auto cmds = random_scene(rng);
    const Out on = paint(cmds, false, true), on_ref = paint(cmds, true, true);
    const Out off = paint(cmds, false, false), off_ref = paint(cmds, true, false);
    require(on.status == off.status && on.status == on_ref.status && off.status == off_ref.status, "estado distinto", t);
    if (on.status != s::Status::ok) { ++refused; continue; }
    ++painted;
    require(on.pixels == off.pixels, "RampCursor cambia bytes", t);
    require(on.pixels == on_ref.pixels && off.pixels == off_ref.pixels, "tramos y oraculo distintos", t);
    require(on.samples == off.samples, "RampCursor cambia el numero de muestras", t);
    require(off.hits + off.misses == 0, "apagado, alguna muestra pasa por RampCursor", t);
    require(on_ref.hits + on_ref.misses == 0, "el oraculo usa RampCursor", t);
    compared += on.pixels.size();
    by_cursor += on.hits + on.misses;
  }
  std::printf("%d escenas pintadas (%d rechazadas), %llu bytes comparados; %llu muestras por RampCursor\n",
              painted, refused, (unsigned long long)compared, (unsigned long long)by_cursor);
  require(painted >= 300, "pocas escenas pintadas");
  require(by_cursor > 1000000, "pocas muestras por RampCursor");
}
}  // namespace

int main() {
  unit();
  scenes();
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::printf("ok\n");
  return 0;
}
