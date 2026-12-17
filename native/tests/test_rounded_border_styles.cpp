// Render propio, T4.2 decimosexto paso: bordes con radios (uniformes, por
// esquina o elipticos) con algun lado doble, groove o ridge. En los pixeles de
// las cajas de esquina cuyo tono no decide shade_rounded_block, el bucle de
// muestras va a rounded_styled_sums, que calcula una vez por pixel los tres
// contornos intermedios de shade_rounded (border_math::RoundedInsets) en lugar
// de rehacerlos en cada muestra. Esta prueba fija:
//  1. que inside(g, make_inset(g, amount), x, y) da lo mismo que
//     inside_inset(g, amount, x, y), y shade_rounded_with lo mismo que
//     shade_rounded, en muestras densas de grupos al azar, tambien sobre los
//     limites exactos (profundidad igual al umbral, centro de cada elipse,
//     puntos de la elipse) y con radios menores que el grosor;
//  2. que pintar con el atajo y sin el (rounded_styled_off), por tramos y por
//     el oraculo, da los mismos bytes, con grupos al azar en posiciones y
//     grosores fraccionarios, radios por esquina y elipticos, lados ausentes,
//     estilos mezclados (tambien punteado, discontinuo, inset y outset), alfa
//     parcial, desplazamientos fraccionarios y recortes redondeados;
//  3. que el atajo se usa de verdad (pixeles y muestras con contorno), y que
//     un grupo sin lados doble, groove ni ridge nunca entra;
//  4. que corner_box manda al atajo exactamente los pixeles cuyo tono no
//     decide shade_rounded_block y que pueden tener una muestra de un lado
//     doble, groove o ridge (un pixel con tono decidido sigue en
//     corner_uniform_sums, que es mas barato).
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
constexpr int W = 320, H = 260;
const std::uint32_t layered[] = {AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_RIDGE};
const std::uint32_t others[] = {AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_DOTTED,
                                AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET};

// Grupo con radios al azar. with_layered: al menos un lado doble, groove o
// ridge; sin el, ninguno.
p::BorderGroup random_group(std::mt19937& rng, int t, bool with_layered) {
  std::uniform_real_distribution<double> U(0, 1);
  const auto coord = [&](double v) { return t % 3 == 0 ? v : t % 3 == 1 ? std::floor(v * 8) / 8 : std::floor(v * 2) / 2; };
  const double l = coord(4 + U(rng) * 30), top = coord(4 + U(rng) * 30);
  const double w = coord(40 + U(rng) * (W - 50 - l)), h = coord(40 + U(rng) * (H - 50 - top));
  double th[4];
  for (double& v : th) {
    const double r = U(rng);
    v = r < .06 ? 0 : r < .25 ? coord(.5 + U(rng) * 3) : r < .9 ? coord(3 + U(rng) * 9) : coord(12 + U(rng) * 14);
  }
  if (th[1] + th[3] >= w - 2) th[1] = th[3] = 3;
  if (th[0] + th[2] >= h - 2) th[0] = th[2] = 3;
  p::BorderGroup g{};
  g.outer = {float(l), float(top), float(w), float(h)};
  g.inner = {float(l + th[3]), float(top + th[0]), float(w - th[1] - th[3]), float(h - th[0] - th[2])};
  for (int s = 0; s < 4; ++s) {
    const bool lay = with_layered && U(rng) < .6;
    const std::uint32_t style = lay ? layered[std::size_t(U(rng) * 3) % 3] : others[std::size_t(U(rng) * 5) % 5];
    const float a = U(rng) < .5 ? 1.f : float(.2 + U(rng) * .8);
    g.sides[std::size_t(s)] = {th[s] > 0 && U(rng) < .93, int(style), {float(U(rng)), float(U(rng)), float(U(rng)), a}};
  }
  if (with_layered) {
    bool any = false;
    for (int s = 0; s < 4; ++s) any = any || (g.sides[std::size_t(s)].present && bm::layered_rounded(g.sides[std::size_t(s)].style));
    if (!any) {
      const int s = int(std::max_element(th, th + 4) - th);
      g.sides[std::size_t(s)].present = true; g.sides[std::size_t(s)].style = int(layered[std::size_t(t) % 3]);
    }
  }
  if (!g.sides[0].present && !g.sides[1].present && !g.sides[2].present && !g.sides[3].present)
    g.sides[std::size_t(std::max_element(th, th + 4) - th)].present = true;
  // Radios: uniformes, por esquina o elipticos, a veces 0 o menores que el
  // grosor; reducidos con la regla de CSS si no caben.
  float rx[4], ry[4];
  const int kind = t % 4;
  const double rmax = std::min(w, h) / 2;
  for (int c = 0; c < 4; ++c) {
    const double base = U(rng) < .12 ? 0 : U(rng) < .2 ? U(rng) * 4 : 2 + U(rng) * rmax;
    rx[c] = float(kind == 0 && c > 0 ? rx[0] : base);
    ry[c] = float(kind == 0 && c > 0 ? ry[0] : kind == 3 ? base * (.3 + U(rng) * 1.4) : base);
  }
  double f = 1;
  f = std::min(f, w / std::max(1e-9, double(rx[0]) + rx[1])); f = std::min(f, w / std::max(1e-9, double(rx[3]) + rx[2]));
  f = std::min(f, h / std::max(1e-9, double(ry[0]) + ry[3])); f = std::min(f, h / std::max(1e-9, double(ry[1]) + ry[2]));
  if (f < 1) for (int c = 0; c < 4; ++c) { rx[c] = float(rx[c] * f * .999); ry[c] = float(ry[c] * f * .999); }
  if (rx[0] == 0 && ry[0] == 0 && rx[1] == 0 && rx[2] == 0 && rx[3] == 0) { rx[0] = ry[0] = 6; }
  auto& o = g.outer_radii;
  o.top_left_x = rx[0]; o.top_left_y = ry[0]; o.top_right_x = rx[1]; o.top_right_y = ry[1];
  o.bottom_right_x = rx[2]; o.bottom_right_y = ry[2]; o.bottom_left_x = rx[3]; o.bottom_left_y = ry[3];
  const auto less = [](float r, double v) { return float(std::max(0.0, double(r) - v)); };
  auto& q = g.inner_radii;
  q.top_left_x = less(rx[0], th[3]); q.top_left_y = less(ry[0], th[0]); q.top_right_x = less(rx[1], th[1]); q.top_right_y = less(ry[1], th[0]);
  q.bottom_right_x = less(rx[2], th[1]); q.bottom_right_y = less(ry[2], th[2]); q.bottom_left_x = less(rx[3], th[3]); q.bottom_left_y = less(ry[3], th[2]);
  return g;
}

struct Case { p::BorderGroup g; float dx{}, dy{}; bool clip{}; p::Rect clip_rect{}; float clip_r{}; };

std::vector<std::uint8_t> paint(const Case& c, bool reference, bool fast) {
  k::rounded_styled_off = !fast;
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  std::vector<p::Command> commands;
  if (c.clip) commands.push_back(p::PushClip{c.clip_rect, {c.clip_r, c.clip_r, c.clip_r, c.clip_r, c.clip_r, c.clip_r, c.clip_r, c.clip_r}});
  if (c.dx != 0 || c.dy != 0) commands.push_back(p::PushTransform{{1, 0, 0, 1, c.dx, c.dy}});
  commands.push_back(c.g);
  if (c.dx != 0 || c.dy != 0) commands.push_back(p::PopTransform{});
  if (c.clip) commands.push_back(p::PopClip{});
  auto prepared = p::prepare(p::Snapshot{commands});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { k::rounded_styled_off = false; return {}; }
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  k::rounded_styled_off = false;
  if (r.status != s::Status::ok) return {};
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (store.confirmed_view(view, v, seq) != FrameStatus::ok) { std::fprintf(stderr, "FAIL view\n"); std::exit(1); }
  return {view.begin(), view.end()};
}
}  // namespace

int main() {
  std::mt19937 rng(20261218u);
  std::uniform_real_distribution<double> U(0, 1);
  // 1. inside y make_inset frente a inside_inset; shade_rounded_with frente
  // a shade_rounded.
  std::uint64_t samples = 0, inside_count = 0, edge_samples = 0, shade_samples = 0;
  for (int t = 0; t < 300; ++t) {
    const auto g = random_group(rng, t, true);
    const auto third = [&](int s) { return bm::thickness(g, s) / 3; };
    const auto two = [&](int s) { const double w = bm::thickness(g, s); return w - w / 3; };
    const auto half = [&](int s) { return bm::thickness(g, s) / 2; };
    const bm::Inset a = bm::make_inset(g, third), b = bm::make_inset(g, two), c = bm::make_inset(g, half);
    const bm::RoundedInsets all = bm::rounded_insets(g);
    for (int i = 0; i < 3000; ++i) {
      double x = g.outer.x - 1 + U(rng) * (g.outer.width + 2), y = g.outer.y - 1 + U(rng) * (g.outer.height + 2);
      const int which = i % 3;
      const bm::Inset& in = which == 0 ? a : which == 1 ? b : c;
      if (i % 5 == 1) {
        // En un limite exacto: profundidad igual al umbral de un lado, o el
        // centro de una elipse en una coordenada, o un punto de la elipse.
        const int kk = int(U(rng) * 4) % 4;
        const int mode = int(U(rng) * 3) % 3;
        if (mode == 0) {
          if (kk == 0) y = g.outer.y + in.w[0]; else if (kk == 1) x = double(g.outer.x) + g.outer.width - in.w[1];
          else if (kk == 2) y = double(g.outer.y) + g.outer.height - in.w[2]; else x = g.outer.x + in.w[3];
        } else if (mode == 1) {
          if (U(rng) < .5) x = in.cx[kk]; else y = in.cy[kk];
        } else {
          const double ang = U(rng) * 6.283185307179586, rxx = std::sqrt(in.rx2[kk]), ryy = std::sqrt(in.ry2[kk]);
          x = in.cx[kk] + rxx * std::cos(ang); y = in.cy[kk] + ryy * std::sin(ang);
        }
        ++edge_samples;
      }
      const bool fast = bm::inside(g, in, x, y);
      const bool slow = which == 0 ? bm::inside_inset(g, third, x, y) : which == 1 ? bm::inside_inset(g, two, x, y) : bm::inside_inset(g, half, x, y);
      require(fast == slow, "inside = inside_inset", t);
      ++samples; inside_count += fast;
      for (int side = 0; side < 4; ++side) {
        const double f1 = bm::shade_rounded_with(g, all, side, x, y), f2 = bm::shade_rounded(g, side, x, y);
        require(f1 == f2, "shade_rounded_with = shade_rounded", t);
        ++shade_samples;
      }
    }
  }
  require(samples > 500000 && inside_count > 10000 && inside_count < samples && edge_samples > 100000, "muestras dentro, fuera y en los limites");
  std::printf("contornos: %llu muestras (%llu dentro, %llu en un limite), %llu tonos\n", (unsigned long long)samples,
              (unsigned long long)inside_count, (unsigned long long)edge_samples, (unsigned long long)shade_samples);

  // 2 y 3. Bytes con y sin el atajo.
  int groups = 0, clipped = 0, translated = 0, refused = 0, compared = 0;
  for (int t = 0; t < 360; ++t) {
    Case c;
    c.g = random_group(rng, t, true);
    if (t % 4 == 1) { c.dx = float(std::floor((U(rng) * 6 - 3) * 64) / 64); c.dy = float(std::floor((U(rng) * 6 - 3) * 64) / 64); }
    if (t % 5 == 2) {
      const double cx = c.g.outer.x + U(rng) * c.g.outer.width * .5, cy = c.g.outer.y + U(rng) * c.g.outer.height * .5;
      c.clip = true; c.clip_rect = {float(cx), float(cy), float(10 + U(rng) * (W - cx)), float(10 + U(rng) * (H - cy))};
      c.clip_r = float(1 + U(rng) * 20);
    }
    ++groups; translated += c.dx != 0 || c.dy != 0; clipped += c.clip;
    for (const bool reference : {true, false}) {
      const auto fast = paint(c, reference, true), slow = paint(c, reference, false);
      if (fast.empty() || slow.empty()) { require(fast.empty() == slow.empty(), "mismo estado", t); ++refused; continue; }
      ++compared;
      if (fast != slow) {
        std::size_t first = 0; while (first < fast.size() && fast[first] == slow[first]) ++first;
        std::fprintf(stderr, "  caso %d %s: pixel %zu %zu atajo %d sin atajo %d\n", t, reference ? "oraculo" : "tramos", (first / 4) % W, (first / 4) / W,
                     fast[first], slow[first]);
      }
      require(fast == slow, reference ? "oraculo: atajo = bucle de muestras" : "tramos: atajo = bucle de muestras", t);
    }
  }
  require(compared > 4 * refused, "casi todos los grupos se pintan");
  require(translated > 50 && clipped > 50, "grupos trasladados y con recorte");
#ifdef AETHER_ROUNDED_STYLE_COUNT
  require(k::rounded_styled_pixels > 20000 && k::rounded_styled_samples > 1000000, "el atajo resuelve pixeles y muestras con contorno");
  std::printf("atajo: %llu pixeles, %llu muestras con contorno\n", k::rounded_styled_pixels, k::rounded_styled_samples);
  // Sin lados doble, groove ni ridge el atajo no entra.
  const auto before = k::rounded_styled_pixels;
  int plain = 0;
  for (int t = 0; t < 80; ++t) {
    Case c;
    c.g = random_group(rng, t, false);
    if (paint(c, t % 2 == 0, true).empty()) continue;
    ++plain;
  }
  require(plain > 50 && k::rounded_styled_pixels == before, "sin estilos de contorno el atajo no entra");
#endif
  // 4. La decision de corner_box, pixel a pixel.
  std::uint64_t routed = 0, decided = 0, plain_boxes = 0;
  for (int t = 0; t < 120; ++t) {
    const auto g = random_group(rng, t, t % 4 != 3);
    const k::Corners outer = k::corners_of(g.outer_radii), inner = k::corners_of(g.inner_radii);
    const k::Rect original{double(g.outer.x), double(g.outer.y), double(g.outer.x) + g.outer.width, double(g.outer.y) + g.outer.height};
    const k::Rect inner_original{double(g.inner.x), double(g.inner.y), double(g.inner.x) + g.inner.width, double(g.inner.y) + g.inner.height};
    for (int y = int(std::floor(g.outer.y)) - 1; y <= int(std::ceil(g.outer.y + g.outer.height)); ++y)
      for (int x = int(std::floor(g.outer.x)) - 1; x <= int(std::ceil(g.outer.x + g.outer.width)); ++x) {
        const double x0 = x + .5 / 16, x1 = x + 15.5 / 16, y0 = y + .5 / 16, y1 = y + 15.5 / 16;
        const int box = k::corner_box(g, original, inner_original, outer, inner, x0, x1, y0, y1, 0, 0);
        if (box == k::box_no_side) continue;
        const int tone = box >> k::box_shade_shift, uniform = (box & 7) - 2;
        bool layered_possible = false;
        for (int side = 0; side < 4; ++side)
          if ((uniform < 0 || side == uniform) && g.sides[std::size_t(side)].present && bm::layered_rounded(g.sides[std::size_t(side)].style))
            layered_possible = true;
        const bool undecided = uniform < 0 || bm::shade_rounded_block(g, uniform, x0, x1, y0, y1) < 0;
        const bool want = layered_possible && undecided;
        require((tone == k::box_rounded_styled) == want, "corner_box manda al atajo justo los pixeles sin tono decidido con contorno", t);
        if (tone == k::box_rounded_styled) ++routed;
        else if (layered_possible) ++decided;
        else ++plain_boxes;
      }
  }
  require(routed > 5000 && decided > 5000 && plain_boxes > 5000, "pixeles al atajo, con tono decidido y sin contorno");
  std::printf("corner_box: %llu al atajo, %llu con tono decidido, %llu sin lados de contorno\n", (unsigned long long)routed,
              (unsigned long long)decided, (unsigned long long)plain_boxes);
  std::printf("%d grupos (%d trasladados, %d con recorte), %d pinturas comparadas, %d rechazadas\n", groups, translated, clipped, compared, refused);
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::printf("ok\n");
  return 0;
}
