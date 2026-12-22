#pragma once
// Filtro de fondo en la CPU (T4.9): ejecuta un filters::Plan fila a fila.
//
// Cada etapa (leer, reducir, desenfocar, ampliar) da sus filas de arriba abajo
// y guarda solo las que la siguiente aun necesita, asi que la memoria es de
// unas decenas de filas y no de la superficie. Una fila de salida solo depende
// de filas de entrada que se leen antes de emitirla, y las filas de entrada se
// leen una vez y en orden: el resultado se puede escribir sobre la misma
// superficie que se lee, sin copiarla.
//
// Los valores van en float en escala 0..255, cuatro por pixel (b, g, r, a).
// Los bucles recorren filas enteras sin ramas para que el compilador los
// vectorice; no hay instrucciones propias de una arquitectura.
#include "../filters/backdrop_plan.h"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <vector>

#if defined(_MSC_VER)
#define AETHER_FILTER_RESTRICT __restrict
#else
#define AETHER_FILTER_RESTRICT __restrict__
#endif

namespace aether::rendering::software::backdrop {
namespace f = aether::rendering::filters;
using f::Range;

// Filas de una etapa: row(y) da los valores de las columnas pedidas al
// construirla. Las filas se piden en orden no decreciente; el puntero vale
// hasta la siguiente llamada.
struct Rows {
 virtual ~Rows() = default;
 virtual const float* row(int y) = 0;
};

inline void apply_colors(const f::ColorStep* steps, int count, float* AETHER_FILTER_RESTRICT v, std::size_t pixels) noexcept {
 for (int k = 0; k < count; ++k) {
  const auto& m = steps[k].m;
  for (std::size_t i = 0; i < pixels; ++i) {
   float* p = v + i * 4;
   const float b = p[0], g = p[1], r = p[2], a = p[3];
   for (int c = 0; c < 3; ++c) {
    const float n = m[c][0] * b + m[c][1] * g + m[c][2] * r + m[c][3] * a;
    p[c] = n > 0 ? (n < a ? n : a) : 0.0f;
   }
  }
 }
}

// Entrada de un grupo: una imagen de width x height de la que `inner` da las
// columnas de `have` (dentro de la imagen). Aplica los colores del grupo y
// repite los bordes para dar las columnas `want`, con y tambien acotada.
class Edge final : public Rows {
public:
 Edge(Rows& inner, Range have, Range want, int height, const f::ColorStep* colors, int color_count)
  : inner_(inner), have_(have), want_(want), height_(height), colors_(colors), color_count_(color_count),
    data_(std::size_t(want.b - want.a) * 4) {}
 const float* row(int y) override {
  y = std::clamp(y, 0, height_ - 1);
  if (y == last_) return data_.data();
  last_ = y;
  const float* in = inner_.row(y);
  float* own = data_.data() + std::size_t(have_.a - want_.a) * 4;
  const std::size_t n = std::size_t(have_.b - have_.a);
  std::memcpy(own, in, n * 4 * sizeof(float));
  apply_colors(colors_, color_count_, own, n);
  for (int x = want_.a; x < have_.a; ++x) std::memcpy(data_.data() + std::size_t(x - want_.a) * 4, own, 4 * sizeof(float));
  const float* last = own + (n - 1) * 4;
  for (int x = have_.b; x < want_.b; ++x) std::memcpy(data_.data() + std::size_t(x - want_.a) * 4, last, 4 * sizeof(float));
  return data_.data();
 }
private:
 Rows& inner_;
 Range have_, want_;
 int height_, last_{-1};
 const f::ColorStep* colors_;
 int color_count_;
 std::vector<float> data_;
};

// Mitad de tamano con [1 3 3 1] / 8 por eje: celdas `want` desde las de
// halved_input(want).
class Halve final : public Rows {
public:
 Halve(Rows& inner, Range want) : inner_(inner), n_(std::size_t(want.b - want.a) * 4), ring_(n_ * 4), out_(n_) {}
 const float* row(int y) override {
  const int top = 2 * y - 1;
  if (!started_ || next_ < top) { next_ = top; started_ = true; }
  for (; next_ <= top + 3; ++next_) {
   const float* AETHER_FILTER_RESTRICT in = inner_.row(next_);
   float* AETHER_FILTER_RESTRICT to = line(next_);
   for (std::size_t i = 0; i < n_; i += 4)
    for (std::size_t c = 0; c < 4; ++c)
     to[i + c] = (in[2 * i + c] + in[2 * i + 12 + c]) * .125f + (in[2 * i + 4 + c] + in[2 * i + 8 + c]) * .375f;
  }
  const float* AETHER_FILTER_RESTRICT a = line(top);
  const float* AETHER_FILTER_RESTRICT b = line(top + 1);
  const float* AETHER_FILTER_RESTRICT c = line(top + 2);
  const float* AETHER_FILTER_RESTRICT d = line(top + 3);
  float* AETHER_FILTER_RESTRICT o = out_.data();
  for (std::size_t i = 0; i < n_; ++i) o[i] = (a[i] + d[i]) * .125f + (b[i] + c[i]) * .375f;
  return o;
 }
private:
 float* line(int y) noexcept { return ring_.data() + std::size_t(y & 3) * n_; }
 Rows& inner_;
 std::size_t n_;
 int next_{};
 bool started_{};
 std::vector<float> ring_, out_;
};

// Gaussiana separable: celdas `want` desde `want` ampliado en el radio.
class Gauss final : public Rows {
public:
 Gauss(Rows& inner, Range want, const f::Blur& blur)
  : inner_(inner), blur_(blur), taps_(2 * blur.radius + 1), n_(std::size_t(want.b - want.a) * 4),
    ring_(n_ * std::size_t(taps_)), out_(n_) {}
 const float* row(int y) override {
  const int r = blur_.radius, top = y - r;
  if (!started_ || next_ < top) { next_ = top; started_ = true; }
  for (; next_ <= y + r; ++next_) {
   const float* in = inner_.row(next_) + std::size_t(r) * 4;
   sum(line(next_), [in](int k) { return in + std::ptrdiff_t(k) * 4; });
  }
  sum(out_.data(), [this, y](int k) { return static_cast<const float*>(line(y + k)); });
  return out_.data();
 }
private:
 float* line(int y) noexcept { return ring_.data() + std::size_t(((y % taps_) + taps_) % taps_) * n_; }
 // out[i] = w0 at(0)[i] + suma de wk (at(-k)[i] + at(k)[i]), por bloques para
 // que la suma viva en registros.
 template<class At> void sum(float* AETHER_FILTER_RESTRICT out, const At& at) noexcept {
  constexpr std::size_t block = 16;
  const int r = blur_.radius;
  const float *lo[f::max_radius + 1], *hi[f::max_radius + 1];
  for (int k = 0; k <= r; ++k) { lo[k] = at(-k); hi[k] = at(k); }
  const auto& w = blur_.weight;
  std::size_t i = 0;
  for (; i + block <= n_; i += block) {
   float acc[block];
   for (std::size_t j = 0; j < block; ++j) acc[j] = w[0] * lo[0][i + j];
   for (int k = 1; k <= r; ++k) {
    const float wk = w[k];
    const float* AETHER_FILTER_RESTRICT a = lo[k] + i;
    const float* AETHER_FILTER_RESTRICT b = hi[k] + i;
    for (std::size_t j = 0; j < block; ++j) acc[j] += wk * (a[j] + b[j]);
   }
   for (std::size_t j = 0; j < block; ++j) out[i + j] = acc[j];
  }
  for (; i < n_; ++i) {
   float acc = w[0] * lo[0][i];
   for (int k = 1; k <= r; ++k) acc += w[k] * (lo[k][i] + hi[k][i]);
   out[i] = acc;
  }
 }
 Rows& inner_;
 f::Blur blur_;
 int taps_;
 std::size_t n_;
 int next_{};
 bool started_{};
 std::vector<float> ring_, out_;
};

// Ampliacion bilineal: pixeles `want` desde las celdas blurred_cells(want).
class Enlarge final : public Rows {
public:
 Enlarge(Rows& inner, Range want, int shift)
  : inner_(inner), want_(want), shift_(shift), n_(std::size_t(want.b - want.a) * 4), first_(f::blurred_cells(want, shift).a),
    ring_(n_ * 2), out_(n_) {}
 const float* row(int y) override {
  const int cell = f::cell_of(y, shift_);
  if (!started_ || next_ < cell) { next_ = cell; started_ = true; }
  const float unit = 1.0f / float(2 << shift_);
  for (; next_ <= cell + 1; ++next_) {
   const float* in = inner_.row(next_);
   float* AETHER_FILTER_RESTRICT to = line(next_);
   for (int x = want_.a; x < want_.b; ++x, to += 4) {
    const float* p = in + std::size_t(f::cell_of(x, shift_) - first_) * 4;
    const float t = float(f::phase_of(x, shift_)) * unit;
    for (int c = 0; c < 4; ++c) to[c] = p[c] + (p[4 + c] - p[c]) * t;
   }
  }
  const float t = float(f::phase_of(y, shift_)) * unit;
  const float* AETHER_FILTER_RESTRICT a = line(cell);
  const float* AETHER_FILTER_RESTRICT b = line(cell + 1);
  float* AETHER_FILTER_RESTRICT o = out_.data();
  for (std::size_t i = 0; i < n_; ++i) o[i] = a[i] + (b[i] - a[i]) * t;
  return o;
 }
private:
 float* line(int y) noexcept { return ring_.data() + std::size_t(y & 1) * n_; }
 Rows& inner_;
 Range want_;
 int shift_;
 std::size_t n_;
 int first_, next_{};
 bool started_{};
 std::vector<float> ring_, out_;
};

// Pixeles en bytes de la superficie: read(y, a, b, to) deja en `to` los de las
// columnas [a, b) de la fila y, siempre dentro de la superficie.
template<class Read> class Pixels final : public Rows {
public:
 Pixels(const Read& read, Range want) : read_(read), want_(want), bytes_(std::size_t(want.b - want.a) * 4), data_(bytes_.size()) {}
 const float* row(int y) override {
  read_(y, want_.a, want_.b, bytes_.data());
  const std::uint8_t* AETHER_FILTER_RESTRICT in = bytes_.data();
  float* AETHER_FILTER_RESTRICT to = data_.data();
  for (std::size_t i = 0, n = bytes_.size(); i < n; ++i) to[i] = float(in[i]);
  return to;
 }
private:
 const Read& read_;
 Range want_;
 std::vector<std::uint8_t> bytes_;
 std::vector<float> data_;
};

// Aplica el plan y llama a emit(y, bytes) por cada fila de `out`, de arriba
// abajo, con los pixeles (b, g, r, a) de sus columnas. `out` esta dentro de la
// superficie de width x height y no es vacia. emit devuelve false para parar.
// Puede lanzar std::bad_alloc.
template<class Read, class Emit> bool run(const f::Plan& plan, int width, int height, f::Box out, const Read& read, const Emit& emit) {
 // Columnas que da cada grupo; la ultima, las de salida.
 std::array<Range, f::max_steps + 1> columns{};
 const int groups = plan.group_count;
 columns[std::size_t(groups)] = {out.l, out.r};
 for (int k = groups - 1; k >= 0; --k)
  columns[std::size_t(k)] = f::clamp_range(f::group_input(plan.groups[std::size_t(k)], columns[std::size_t(k) + 1]), width);
 Pixels<Read> source(read, columns[0]);
 std::vector<std::unique_ptr<Rows>> stages;
 Rows* last = &source;
 const auto add = [&](std::unique_ptr<Rows> s) { stages.push_back(std::move(s)); last = stages.back().get(); };
 for (int k = 0; k < groups; ++k) {
  const auto& g = plan.groups[std::size_t(k)];
  const Range have = columns[std::size_t(k)], want = columns[std::size_t(k) + 1];
  add(std::make_unique<Edge>(*last, have, f::group_input(g, want), height, plan.colors.data() + g.first_color, g.colors));
  if (!g.blurred) continue;
  // Celdas de cada nivel, del reducido al completo.
  std::array<Range, 32> level{};
  const Range blurred = f::blurred_cells(want, g.blur.shift);
  level[std::size_t(g.blur.shift)] = {blurred.a - g.blur.radius, blurred.b + g.blur.radius};
  for (int s = g.blur.shift; s > 0; --s) level[std::size_t(s) - 1] = f::halved_input(level[std::size_t(s)]);
  for (int s = 1; s <= g.blur.shift; ++s) add(std::make_unique<Halve>(*last, level[std::size_t(s)]));
  add(std::make_unique<Gauss>(*last, blurred, g.blur));
  if (g.blur.shift) add(std::make_unique<Enlarge>(*last, want, g.blur.shift));
 }
 const std::size_t n = std::size_t(out.r - out.l) * 4;
 std::vector<std::uint8_t> bytes(n);
 for (int y = out.t; y < out.b; ++y) {
  const float* AETHER_FILTER_RESTRICT in = last->row(y);
  std::uint8_t* AETHER_FILTER_RESTRICT to = bytes.data();
  for (std::size_t i = 0; i < n; ++i) to[i] = std::uint8_t(int(in[i] + .5f));
  if (!emit(y, static_cast<const std::uint8_t*>(to))) return false;
 }
 return true;
}

} // namespace aether::rendering::software::backdrop
