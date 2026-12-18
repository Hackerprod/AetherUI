// Render propio, T4.2 decimoctavo paso: pixeles de interior de banda
// (dash_band_pixels) de un lado doble, groove, ridge, inset u outset. Su suma
// de 256 muestras solo depende del dibujo, del lado y de los bordes de fila del
// pixel (lados de arriba y abajo) o de columna (izquierda y derecha), asi que
// layered_band_sums la recuerda por fila o columna y la copia. Esta prueba fija:
//  1. que pintar con el recuerdo y sin el (layered_band_memo_off), por tramos
//     y por el oraculo, da los mismos bytes, con varios grupos por cuadro
//     (tambien copias del mismo grupo en las mismas filas o columnas con otro
//     color u otro estilo, para que el recuerdo de un dibujo no sirva a otro),
//     con y sin radios, posiciones y grosores fraccionarios, lados ausentes,
//     estilos mezclados, alfa parcial, desplazamientos fraccionarios y recortes
//     rectangulares fraccionarios o redondeados;
//  2. lo mismo con lados de mas de 64 pixeles de grosor, donde dos filas (o
//     columnas) de la misma banda caen en la misma entrada del recuerdo y solo
//     los bordes de la fila o columna las distinguen;
//  3. que el recuerdo se usa de verdad (pixeles que copian la suma, en filas y
//     en columnas) y que apagado no copia ninguno.
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include "../src/rendering/software/border_math.h"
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
namespace k = aether::rendering::software::render_kernel;
namespace bm = aether::rendering::software::border_math;

namespace {
int failures = 0;
void require(bool ok, const char* what, int t = -1) {
  if (!ok) { if (failures < 20) std::fprintf(stderr, "FAIL caso %d: %s\n", t, what); ++failures; }
}
constexpr int W = 360, H = 280;
const std::uint32_t layered[] = {AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_RIDGE,
                                 AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET};
const std::uint32_t others[] = {AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_DOTTED};

p::BorderGroup random_group(std::mt19937& rng, int t, double l, double top, double w, double h, bool radii) {
  std::uniform_real_distribution<double> U(0, 1);
  const auto coord = [&](double v) { return t % 3 == 0 ? v : t % 3 == 1 ? std::floor(v * 8) / 8 : std::floor(v * 2) / 2; };
  double th[4];
  for (double& v : th) {
    const double r = U(rng);
    v = r < .05 ? 0 : r < .2 ? coord(.5 + U(rng) * 3) : r < .9 ? coord(3 + U(rng) * 9) : coord(12 + U(rng) * 10);
  }
  if (th[1] + th[3] >= w - 2) th[1] = th[3] = 3;
  if (th[0] + th[2] >= h - 2) th[0] = th[2] = 3;
  p::BorderGroup g{};
  g.outer = {float(l), float(top), float(w), float(h)};
  g.inner = {float(l + th[3]), float(top + th[0]), float(w - th[1] - th[3]), float(h - th[0] - th[2])};
  bool any = false;
  for (int s = 0; s < 4; ++s) {
    const bool lay = U(rng) < .75;
    const std::uint32_t style = lay ? layered[std::size_t(U(rng) * 5) % 5] : others[std::size_t(U(rng) * 3) % 3];
    const float a = U(rng) < .5 ? 1.f : float(.2 + U(rng) * .8);
    g.sides[std::size_t(s)] = {th[s] > 0 && U(rng) < .94, int(style), {float(U(rng)), float(U(rng)), float(U(rng)), a}};
    any = any || (g.sides[std::size_t(s)].present && bm::layered(int(style)));
  }
  if (!any) {
    const int s = int(std::max_element(th, th + 4) - th);
    g.sides[std::size_t(s)].present = true; g.sides[std::size_t(s)].style = int(layered[std::size_t(t) % 5]);
  }
  if (radii) {
    float rx[4], ry[4];
    const double rmax = std::min(w, h) / 2;
    for (int c = 0; c < 4; ++c) {
      rx[c] = float(U(rng) < .15 ? 0 : 2 + U(rng) * rmax * .8);
      ry[c] = float(t % 2 ? rx[c] : U(rng) < .15 ? 0 : 2 + U(rng) * rmax * .8);
      if (rx[c] == 0 || ry[c] == 0) rx[c] = ry[c] = 0;
    }
    auto& o = g.outer_radii;
    o.top_left_x = rx[0]; o.top_left_y = ry[0]; o.top_right_x = rx[1]; o.top_right_y = ry[1];
    o.bottom_right_x = rx[2]; o.bottom_right_y = ry[2]; o.bottom_left_x = rx[3]; o.bottom_left_y = ry[3];
    const auto less = [](float r, double v) { return float(std::max(0.0, double(r) - v)); };
    auto& q = g.inner_radii;
    q.top_left_x = less(rx[0], th[3]); q.top_left_y = less(ry[0], th[0]); q.top_right_x = less(rx[1], th[1]); q.top_right_y = less(ry[1], th[0]);
    q.bottom_right_x = less(rx[2], th[1]); q.bottom_right_y = less(ry[2], th[2]); q.bottom_left_x = less(rx[3], th[3]); q.bottom_left_y = less(ry[3], th[2]);
  }
  return g;
}

struct Case {
  std::vector<p::BorderGroup> groups;
  float dx{}, dy{};
  int clip{};  // 0 ninguno, 1 rectangulo fraccionario, 2 redondeado
  p::Rect clip_rect{};
  float clip_r{};
};

struct Painted { std::vector<std::uint8_t> bytes; unsigned long long pixels{}, hits{}; };

Painted paint(const Case& c, bool reference, bool memo) {
  k::layered_band_memo_off = !memo;
  k::layered_band_pixels = 0; k::layered_band_hits = 0;
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  std::vector<p::Command> commands{p::Fill{{0, 0, float(W), float(H)}, {}, {1, 1, 1, 1}}};
  if (c.clip == 1) commands.push_back(p::PushClip{c.clip_rect, {}});
  if (c.clip == 2) commands.push_back(p::PushClip{c.clip_rect, {c.clip_r, c.clip_r, c.clip_r, c.clip_r, c.clip_r, c.clip_r, c.clip_r, c.clip_r}});
  if (c.dx != 0 || c.dy != 0) commands.push_back(p::PushTransform{{1, 0, 0, 1, c.dx, c.dy}});
  for (const auto& g : c.groups) commands.push_back(g);
  if (c.dx != 0 || c.dy != 0) commands.push_back(p::PopTransform{});
  if (c.clip) commands.push_back(p::PopClip{});
  Painted out;
  auto prepared = p::prepare(p::Snapshot{commands});
  if (std::holds_alternative<p::PreparedFrame>(prepared)) {
    const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
    if (r.status == s::Status::ok) {
      std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
      if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
      out.bytes.assign(view.begin(), view.end());
    }
  }
  out.pixels = k::layered_band_pixels; out.hits = k::layered_band_hits;
  k::layered_band_memo_off = false;
  return out;
}
}  // namespace

int main() {
  std::mt19937 rng(20261219u);
  std::uniform_real_distribution<double> U(0, 1);
  int frames = 0, refused = 0, compared = 0, shared_rows = 0, shared_cols = 0;
  unsigned long long pixels = 0, hits = 0;
  for (int t = 0; t < 320; ++t) {
    Case c;
    const bool radii = t % 2 == 1;
    const int n = 1 + t % 4;
    const auto frac = [&](double v) { return t % 3 == 0 ? v : std::floor(v * 4) / 4; };
    const double l = frac(6 + U(rng) * 40), top = frac(6 + U(rng) * 40);
    const double w = frac(50 + U(rng) * 100), h = frac(40 + U(rng) * 80);
    c.groups.push_back(random_group(rng, t, l, top, w, h, radii));
    for (int i = 1; i < n; ++i) {
      const int kind = (t / 4 + i) % 3;
      if (kind == 0) {
        // La misma caja en las mismas filas, mas a la derecha: otro color y a
        // veces otro estilo en cada lado.
        auto g = c.groups[0];
        g.outer.x += float(w + 6 * i); g.inner.x += float(w + 6 * i);
        for (auto& sd : g.sides) {
          sd.color = {float(U(rng)), float(U(rng)), float(U(rng)), sd.color.a};
          if (U(rng) < .4) sd.style = int(layered[std::size_t(U(rng) * 5) % 5]);
        }
        c.groups.push_back(g); ++shared_rows;
      } else if (kind == 1) {
        // La misma caja en las mismas columnas, mas abajo.
        auto g = c.groups[0];
        g.outer.y += float(h + 6 * i); g.inner.y += float(h + 6 * i);
        for (auto& sd : g.sides) {
          sd.color = {float(U(rng)), float(U(rng)), float(U(rng)), sd.color.a};
          if (U(rng) < .4) sd.style = int(layered[std::size_t(U(rng) * 5) % 5]);
        }
        c.groups.push_back(g); ++shared_cols;
      } else {
        const double gl = frac(6 + U(rng) * (W - 120)), gt = frac(6 + U(rng) * (H - 100));
        c.groups.push_back(random_group(rng, t + i, gl, gt, frac(40 + U(rng) * 100), frac(30 + U(rng) * 80), (t + i) % 3 == 0));
      }
    }
    if (t % 4 == 1) { c.dx = float(std::floor((U(rng) * 6 - 3) * 64) / 64); c.dy = float(std::floor((U(rng) * 6 - 3) * 64) / 64); }
    if (t % 5 == 2 || t % 5 == 3) {
      c.clip = t % 5 == 2 ? 1 : 2;
      const double cx = l + U(rng) * w * .4, cy = top + U(rng) * h * .4;
      c.clip_rect = {float(cx + .37), float(cy + .61), float(20 + U(rng) * (W - cx)), float(20 + U(rng) * (H - cy))};
      c.clip_r = float(1 + U(rng) * 20);
    }
    ++frames;
    for (const bool reference : {true, false}) {
      const Painted on = paint(c, reference, true), off = paint(c, reference, false);
      if (on.bytes.empty() || off.bytes.empty()) { require(on.bytes.empty() == off.bytes.empty(), "mismo estado", t); ++refused; continue; }
      ++compared;
      if (on.bytes != off.bytes) {
        std::size_t first = 0; while (first < on.bytes.size() && on.bytes[first] == off.bytes[first]) ++first;
        std::fprintf(stderr, "  caso %d %s: pixel %zu %zu con recuerdo %d sin el %d\n", t, reference ? "oraculo" : "tramos",
                     (first / 4) % W, (first / 4) / W, on.bytes[first], off.bytes[first]);
      }
      require(on.bytes == off.bytes, "los bytes cambian con el recuerdo", t);
      require(on.pixels == off.pixels, "los pixeles de banda con capas cambian con el recuerdo", t);
      require(off.hits == 0, "apagado, el recuerdo copia alguna suma", t);
      pixels += on.pixels; hits += on.hits;
    }
  }
  // 2: lados gruesos, de 66 a 110 pixeles.
  int thick = 0;
  for (int t = 0; t < 80; ++t) {
    Case c;
    const auto frac = [&](double v) { return t % 3 == 0 ? v : std::floor(v * 4) / 4; };
    const double l = frac(4 + U(rng) * 20), top = frac(4 + U(rng) * 10);
    const double w = frac(W - 30 - U(rng) * 20), h = frac(H - 20 - U(rng) * 10);
    p::BorderGroup g = random_group(rng, t, l, top, w, h, t % 2 == 1);
    double th[4];
    for (int s = 0; s < 4; ++s) th[s] = frac(s % 2 == 0 ? 66 + U(rng) * (h / 2 - 76) : 66 + U(rng) * (w / 2 - 76));
    for (int s = 0; s < 4; ++s) {
      g.sides[std::size_t(s)].present = U(rng) < .9;
      g.sides[std::size_t(s)].style = int(layered[std::size_t(U(rng) * 5) % 5]);
    }
    g.inner = {float(l + th[3]), float(top + th[0]), float(w - th[1] - th[3]), float(h - th[0] - th[2])};
    if (t % 2 == 1) {
      const auto less = [](float r, double v) { return float(std::max(0.0, double(r) - v)); };
      const auto& o = g.outer_radii; auto& q = g.inner_radii;
      q.top_left_x = less(o.top_left_x, th[3]); q.top_left_y = less(o.top_left_y, th[0]);
      q.top_right_x = less(o.top_right_x, th[1]); q.top_right_y = less(o.top_right_y, th[0]);
      q.bottom_right_x = less(o.bottom_right_x, th[1]); q.bottom_right_y = less(o.bottom_right_y, th[2]);
      q.bottom_left_x = less(o.bottom_left_x, th[3]); q.bottom_left_y = less(o.bottom_left_y, th[2]);
    }
    c.groups.push_back(g);
    if (t % 4 == 1) { c.dx = float(std::floor((U(rng) * 6 - 3) * 64) / 64); c.dy = float(std::floor((U(rng) * 6 - 3) * 64) / 64); }
    if (t % 5 == 2) { c.clip = 1; c.clip_rect = {float(l + 10.37), float(top + 7.61), float(w - 30), float(h - 20)}; }
    for (const bool reference : {true, false}) {
      const Painted on = paint(c, reference, true), off = paint(c, reference, false);
      if (on.bytes.empty() || off.bytes.empty()) { require(on.bytes.empty() == off.bytes.empty(), "mismo estado (grueso)", t); ++refused; continue; }
      ++thick;
      require(on.bytes == off.bytes, "los bytes cambian con el recuerdo (lados gruesos)", t);
      require(off.hits == 0, "apagado, el recuerdo copia alguna suma (lados gruesos)", t);
      pixels += on.pixels; hits += on.hits;
    }
  }
  require(thick >= 130, "pocas pinturas con lados gruesos");
  std::printf("lados gruesos: %d pinturas comparadas\n", thick);
  std::printf("cuadros: %d (%d con copias en las mismas filas, %d en las mismas columnas), %d pinturas comparadas por tramos y por oraculo, %d rechazadas; "
              "%llu pixeles de banda con capas, %llu con la suma recordada\n",
              frames, shared_rows, shared_cols, compared, refused, pixels, hits);
  require(compared >= 600, "pocas pinturas comparadas");
  require(shared_rows > 40 && shared_cols > 40, "pocas copias en las mismas filas o columnas");
  require(pixels > 200000 && hits > pixels / 2, "el recuerdo casi no se usa");
  if (failures) return 1;
  std::puts("ok");
  return 0;
}
