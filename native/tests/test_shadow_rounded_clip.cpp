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
  c.push_back(p::BoxShadow{{float(sc.bl), float(sc.bt), float(sc.bw), float(sc.bh)}, {},
                           aether_shadow{float(sc.ox), float(sc.oy), float(sc.blur), float(sc.spread),
                                         {sc.color[0], sc.color[1], sc.color[2], sc.color[3]}, 0}});
  for (std::size_t i = 0; i < sc.clips.size(); ++i) c.push_back(p::PopClip{});
  return c;
}

struct Out { std::vector<std::uint8_t> pixels; std::uint64_t work{}, clip_pixels{}, clip_lines{}; s::Status status{}; resolved::Refusal refused{}; };
Out paint(std::vector<p::Command> cmds, bool reference) {
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL resize\n"); std::exit(1); }
  auto prepared = p::prepare(p::Snapshot{std::move(cmds)});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) { std::fprintf(stderr, "FAIL prepare\n"); std::exit(1); }
  const auto r = s::render_general(store, std::get<p::PreparedFrame>(prepared), {}, nullptr, reference);
  Out out; out.status = r.status; out.refused = r.refused; out.work = r.pixel_budget;
  out.clip_pixels = r.cost[s::CostKind::shadow_clip_pixels]; out.clip_lines = r.cost[s::CostKind::shadow_clip_lines];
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
  require(scenes == 160, "todas las escenas se pintan");
  require(nested > 20 && elliptic > 40, "hay recortes anidados y elipticos");
  require(clipped_pixels > 10000, "hay pixeles de esquina que comparar");
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::printf("sombras bajo recorte redondeado: %d escenas (%d anidadas, %d con radios por esquina o elipticos), %llu pixeles de esquina comparados con la definicion escrita aqui (%llu a un nivel), resto igual al recorte rectangular, tramos = oraculo\n",
              scenes, nested, elliptic, (unsigned long long)compared, (unsigned long long)off_by_one);
  return 0;
}
