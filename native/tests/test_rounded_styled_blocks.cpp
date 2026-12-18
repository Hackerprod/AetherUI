// Render propio, T4.2 decimonoveno paso: en rounded_styled_sums (pixeles de
// esquina de un borde con radios con algun lado doble, groove o ridge cuyo
// lado o tono no es comun a las 256 muestras) el lado y el tono se deciden por
// bloques de 4x4 muestras con rounded_uniform_owner y shade_rounded_block, y
// solo los bloques sin decidir prueban muestra a muestra. Esta prueba fija:
//  1. que pintar con bloques y sin ellos (rounded_styled_blocks_off), por
//     tramos y por el oraculo, da los mismos bytes, con radios circulares y
//     elipticos, grandes y pequenos, radios 0 en alguna esquina, grosores de
//     medio pixel a 40 pixeles, distintos por lado, lados ausentes, estilos
//     mezclados (doble, groove, ridge con punteado, discontinuo, solido, inset
//     y outset en otros lados), alfa parcial, posiciones fraccionarias,
//     desplazamientos fraccionarios y recortes rectangulares fraccionarios;
//  2. que los bloques se usan de verdad (muestras cuyo lado y cuyo tono
//     decide su bloque) y que tambien quedan bloques sin decidir, donde se
//     prueba muestra a muestra; apagado, ningun bloque decide nada. Con
//     bloques y sin ellos, las mismas muestras buscan lado y tono.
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

namespace {
int failures = 0;
void require(bool ok, const char* what, int t = -1) {
  if (!ok) { if (failures < 20) std::fprintf(stderr, "FAIL caso %d: %s\n", t, what); ++failures; }
}
constexpr int W = 300, H = 240;
const std::uint32_t rounded_layered[] = {AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_RIDGE};
const std::uint32_t others[] = {AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_DOTTED,
                                AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET};

p::BorderGroup random_group(std::mt19937& rng, int t, double l, double top, double w, double h) {
  std::uniform_real_distribution<double> U(0, 1);
  const auto coord = [&](double v) { return t % 3 == 0 ? v : t % 3 == 1 ? std::floor(v * 8) / 8 : std::floor(v * 2) / 2; };
  double th[4];
  const double base = t % 4 == 0 ? 2 + U(rng) * 6 : t % 4 == 1 ? 6 + U(rng) * 14 : t % 4 == 2 ? 14 + U(rng) * 26 : .5 + U(rng) * 40;
  for (double& v : th) {
    const double r = U(rng);
    v = r < .05 ? 0 : r < .6 ? coord(base) : coord(.5 + U(rng) * base * 1.5);
  }
  if (th[1] + th[3] >= w - 2) th[1] = th[3] = std::floor((w - 4) / 3);
  if (th[0] + th[2] >= h - 2) th[0] = th[2] = std::floor((h - 4) / 3);
  p::BorderGroup g{};
  g.outer = {float(l), float(top), float(w), float(h)};
  g.inner = {float(l + th[3]), float(top + th[0]), float(w - th[1] - th[3]), float(h - th[0] - th[2])};
  bool any = false;
  const bool same = U(rng) < .3;
  const std::uint32_t shared = rounded_layered[std::size_t(U(rng) * 3) % 3];
  for (int s = 0; s < 4; ++s) {
    const bool lay = same || U(rng) < .7;
    const std::uint32_t style = same ? shared : lay ? rounded_layered[std::size_t(U(rng) * 3) % 3] : others[std::size_t(U(rng) * 5) % 5];
    const float a = U(rng) < .5 ? 1.f : float(.2 + U(rng) * .8);
    g.sides[std::size_t(s)] = {th[s] > 0 && U(rng) < .95, int(style), {float(U(rng)), float(U(rng)), float(U(rng)), a}};
    any = any || (g.sides[std::size_t(s)].present && (style == AETHER_BORDER_STYLE_DOUBLE || style == AETHER_BORDER_STYLE_GROOVE ||
                                                     style == AETHER_BORDER_STYLE_RIDGE));
  }
  if (!any) {
    const int s = int(std::max_element(th, th + 4) - th);
    g.sides[std::size_t(s)].present = true; g.sides[std::size_t(s)].style = int(rounded_layered[std::size_t(t) % 3]);
  }
  float rx[4], ry[4];
  const double rmax = std::min(w, h) / 2;
  for (int c = 0; c < 4; ++c) {
    const double r = U(rng);
    rx[c] = float(r < .1 ? 0 : r < .3 ? 1 + U(rng) * 6 : 4 + U(rng) * rmax * .95);
    ry[c] = float(t % 2 ? rx[c] : U(rng) < .1 ? 0 : 3 + U(rng) * rmax * .95);
    if (rx[c] == 0 || ry[c] == 0) rx[c] = ry[c] = 0;
  }
  auto& o = g.outer_radii;
  o.top_left_x = rx[0]; o.top_left_y = ry[0]; o.top_right_x = rx[1]; o.top_right_y = ry[1];
  o.bottom_right_x = rx[2]; o.bottom_right_y = ry[2]; o.bottom_left_x = rx[3]; o.bottom_left_y = ry[3];
  const auto less = [](float r, double v) { return float(std::max(0.0, double(r) - v)); };
  auto& q = g.inner_radii;
  q.top_left_x = less(rx[0], th[3]); q.top_left_y = less(ry[0], th[0]); q.top_right_x = less(rx[1], th[1]); q.top_right_y = less(ry[1], th[0]);
  q.bottom_right_x = less(rx[2], th[1]); q.bottom_right_y = less(ry[2], th[2]); q.bottom_left_x = less(rx[3], th[3]); q.bottom_left_y = less(ry[3], th[2]);
  return g;
}

struct Case {
  std::vector<p::BorderGroup> groups;
  float dx{}, dy{};
  bool clip{};
  p::Rect clip_rect{};
};

struct Painted {
  std::vector<std::uint8_t> bytes;
  unsigned long long owner{}, owner_miss{}, tone{}, tone_miss{};
};

Painted paint(const Case& c, bool reference, bool blocks) {
  k::rounded_styled_blocks_off = !blocks;
  k::rounded_block_owner_samples = k::rounded_block_owner_misses = k::rounded_block_tone_samples = k::rounded_block_tone_misses = 0;
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  std::vector<p::Command> commands{p::Fill{{0, 0, float(W), float(H)}, {}, {1, 1, 1, 1}}};
  if (c.clip) commands.push_back(p::PushClip{c.clip_rect, {}});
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
  out.owner = k::rounded_block_owner_samples; out.owner_miss = k::rounded_block_owner_misses;
  out.tone = k::rounded_block_tone_samples; out.tone_miss = k::rounded_block_tone_misses;
  k::rounded_styled_blocks_off = false;
  return out;
}
}  // namespace

int main() {
  std::mt19937 rng(20261220u);
  std::uniform_real_distribution<double> U(0, 1);
  int refused = 0, compared = 0;
  unsigned long long owner = 0, owner_miss = 0, tone = 0, tone_miss = 0;
  for (int t = 0; t < 400; ++t) {
    Case c;
    const auto frac = [&](double v) { return t % 3 == 0 ? v : std::floor(v * 4) / 4; };
    const int n = 1 + t % 3;
    for (int i = 0; i < n; ++i) {
      const double w = frac(24 + U(rng) * (W - 60)), h = frac(20 + U(rng) * (H - 50));
      const double l = frac(3 + U(rng) * (W - w - 6)), top = frac(3 + U(rng) * (H - h - 6));
      c.groups.push_back(random_group(rng, t + i, l, top, w, h));
    }
    if (t % 4 == 1) { c.dx = float(std::floor((U(rng) * 6 - 3) * 64) / 64); c.dy = float(std::floor((U(rng) * 6 - 3) * 64) / 64); }
    if (t % 7 == 3) {
      c.clip = true;
      c.clip_rect = {float(10.37 + U(rng) * 40), float(7.61 + U(rng) * 30), float(120 + U(rng) * 150), float(100 + U(rng) * 120)};
    }
    for (const bool reference : {true, false}) {
      const Painted on = paint(c, reference, true), off = paint(c, reference, false);
      if (on.bytes.empty() || off.bytes.empty()) { require(on.bytes.empty() == off.bytes.empty(), "mismo estado", t); ++refused; continue; }
      ++compared;
      if (on.bytes != off.bytes) {
        std::size_t first = 0; while (first < on.bytes.size() && on.bytes[first] == off.bytes[first]) ++first;
        std::fprintf(stderr, "  caso %d %s: pixel %zu %zu con bloques %d sin ellos %d\n", t, reference ? "oraculo" : "tramos",
                     (first / 4) % W, (first / 4) / W, on.bytes[first], off.bytes[first]);
      }
      require(on.bytes == off.bytes, "los bytes cambian con los bloques", t);
      require(on.owner + on.owner_miss == off.owner + off.owner_miss, "cambia el numero de muestras con lado por buscar", t);
      require(on.tone + on.tone_miss == off.tone + off.tone_miss, "cambia el numero de muestras con contorno intermedio", t);
      require(off.owner == 0 && off.tone == 0, "apagado, algun bloque decide", t);
      owner += on.owner; owner_miss += on.owner_miss; tone += on.tone; tone_miss += on.tone_miss;
    }
  }
  std::printf("%d pinturas comparadas por tramos y por oraculo, %d rechazadas; muestras con lado por buscar: %llu decididas por su bloque, "
              "%llu una a una; con contorno intermedio: %llu con el tono del bloque, %llu una a una\n",
              compared, refused, owner, owner_miss, tone, tone_miss);
  require(compared >= 700, "pocas pinturas comparadas");
  require(owner > 100000 && owner_miss > 10000, "los bloques casi no deciden el lado, o lo deciden siempre");
  require(tone > 100000 && tone_miss > 10000, "los bloques casi no deciden el tono, o lo deciden siempre");
  if (failures) return 1;
  std::puts("ok");
  return 0;
}
