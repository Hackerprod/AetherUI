#pragma once
// Filtro de fondo (T4.9, T6.11): la cuenta que comparten la CPU y la GPU.
//
// APPLY_BACKDROP_FILTER lee lo ya pintado bajo un elemento, le aplica una
// cadena de filtros y sustituye con el resultado los pixeles de su forma. Este
// archivo no toca pixeles: convierte la cadena en grupos (colores y despues,
// como mucho, un desenfoque) y fija la geometria del desenfoque, que cada
// backend ejecuta igual (software/backdrop_filter.h, gpu/shaders/backdrop.hlsl).
//
// Definicion del resultado, sin referencia a ventanas ni a cajas de dano:
//  - La entrada es la superficie entera (o la capa de opacidad abierta), con
//    alfa premultiplicado. Fuera de la superficie se repite el pixel del borde.
//  - Desenfoque: gaussiana de desviacion sigma en pixeles de dispositivo. Dos
//    desenfoques seguidos son uno (se suman las varianzas).
//  - Con sigma < 4 se hace a tamano completo (paso D = 1). Desde 4, D es la
//    potencia de 2 con sigma / D en [2, 4): la imagen se reduce a la mitad
//    log2(D) veces con el nucleo [1 3 3 1] / 8 por eje, se desenfoca reducida y
//    se amplia con interpolacion bilineal. La varianza de reducir y de ampliar
//    se resta de la gaussiana, asi que la total es sigma al cuadrado. El coste
//    por pixel no crece con sigma. La rejilla reducida esta anclada al (0, 0)
//    de la superficie, no al elemento.
//  - Colores: brightness, contrast y saturate de CSS, escritos sobre valores
//    premultiplicados (lineales en b, g, r, a) y acotados a [0, a] tras cada uno.
#include <array>
#include <cmath>
#include <cstdint>

namespace aether::rendering::filters {

// Mismos valores que aether_backdrop_filter_kind_t y resolved::FilterKind.
enum class Kind : std::uint8_t { blur, brightness, contrast, saturate };
struct Step { Kind kind{}; double amount{}; }; // blur: sigma en pixeles de dispositivo

inline constexpr int max_steps = 16;   // resolved::limits::max_filter_steps
inline constexpr int max_radius = 12;  // celdas a cada lado de la gaussiana
inline constexpr double max_sigma = 1000;
// Radio de CSS (blur(8px)) a desviacion: la de los backends Direct2D y Cairo
// de este repositorio y la de las sombras. Los navegadores usan sigma = radio.
inline constexpr double sigma_of_blur(double radius) noexcept { return radius / 2; }

// Filas b, g, r; columnas b, g, r, a. El alfa no cambia.
struct ColorStep { float m[3][4]{}; };

struct Blur {
 double sigma{};
 int shift{};   // D = 1 << shift
 int radius{};  // de la gaussiana, en celdas de D pixeles
 float weight[max_radius + 1]{}; // weight[0] el centro; suma 1 con los dos lados
};
// Colores [first_color, first_color + colors) y despues, si blurred, el desenfoque.
struct Group { int first_color{}, colors{}; bool blurred{}; Blur blur{}; };

struct Range { int a{}, b{}; }; // [a, b)
struct Box { int l{}, t{}, r{}, b{}; };

struct Plan {
 std::array<ColorStep, max_steps> colors{};
 std::array<Group, max_steps> groups{};
 int color_count{}, group_count{};
 bool identity() const noexcept { return group_count == 0; }
 int blurs() const noexcept { int n = 0; for (int k = 0; k < group_count; ++k) n += groups[std::size_t(k)].blurred; return n; }
};

inline Blur make_blur(double sigma) noexcept {
 Blur b;
 b.sigma = sigma;
 while (sigma / double(1 << b.shift) >= 4) ++b.shift;
 const double d = double(1 << b.shift);
 // Varianza de la cascada [1 3 3 1] / 8: (D^2 - 1) / 4. De la bilineal,
 // promediada en las D fases de los centros de pixel: D^2 / 6 + 1 / 12.
 const double rest = b.shift ? sigma * sigma - (d * d - 1) / 4 - d * d / 6 - 1.0 / 12 : sigma * sigma;
 const double low = std::sqrt(rest) / d;
 b.radius = int(std::ceil(3 * low));
 if (b.radius < 1) b.radius = 1;
 if (b.radius > max_radius) b.radius = max_radius;
 double w[max_radius + 1], sum = 0;
 for (int k = 0; k <= b.radius; ++k) {
  w[k] = std::exp(-double(k) * k / (2 * low * low));
  sum += k ? 2 * w[k] : w[k];
 }
 for (int k = 0; k <= b.radius; ++k) b.weight[k] = float(w[k] / sum);
 return b;
}

inline ColorStep make_color(Kind kind, double amount) noexcept {
 ColorStep c;
 const auto f = [](double v) { return float(v); };
 if (kind == Kind::brightness) {
  for (int k = 0; k < 3; ++k) c.m[k][k] = f(amount);
 } else if (kind == Kind::contrast) {
  for (int k = 0; k < 3; ++k) { c.m[k][k] = f(amount); c.m[k][3] = f(.5 - .5 * amount); }
 } else {
  const double lum[3]{.072, .715, .213}; // b, g, r
  for (int k = 0; k < 3; ++k)
   for (int j = 0; j < 3; ++j) c.m[k][j] = f(lum[j] * (1 - amount) + (j == k ? amount : 0));
 }
 return c;
}

// Pasos de la cadena en orden. Falso si alguno no es valido o no cabe. Los que
// no cambian nada (blur(0), brightness(1)...) no dejan rastro.
inline bool make_plan(const Step* steps, int count, Plan& out) noexcept {
 out = {};
 if (count < 0 || count > max_steps) return false;
 double variance = 0;
 int first = 0;
 const auto close = [&] { // cierra el grupo abierto con su desenfoque
  if (!(variance > 0)) return true;
  const double sigma = std::sqrt(variance);
  if (sigma > max_sigma) return false;
  out.groups[std::size_t(out.group_count++)] = {first, out.color_count - first, true, make_blur(sigma)};
  first = out.color_count;
  variance = 0;
  return true;
 };
 for (int k = 0; k < count; ++k) {
  const Step s = steps[k];
  if (!std::isfinite(s.amount) || s.amount < 0 || s.kind > Kind::saturate) return false;
  if (s.kind == Kind::blur) {
   if (s.amount > max_sigma) return false;
   variance += s.amount * s.amount;
  } else if (s.amount != 1) {
   if (s.amount > 1e6) return false;
   if (!close()) return false;
   out.colors[std::size_t(out.color_count++)] = make_color(s.kind, s.amount);
  }
 }
 if (!close()) return false;
 if (out.color_count > first) out.groups[std::size_t(out.group_count++)] = {first, out.color_count - first, false, {}};
 return true;
}

// ---- Que celdas y que pixeles lee cada etapa ---------------------------------
// Celda reducida a la izquierda del centro del pixel x, y fraccion hacia la
// siguiente en 1 / (2 D). Con D = 1 la celda es el pixel y no hay fraccion.
inline int cell_of(int x, int shift) noexcept { return shift ? (2 * x + 1 - (1 << shift)) >> (shift + 1) : x; }
inline int phase_of(int x, int shift) noexcept { return shift ? (2 * x + 1 - (1 << shift)) & ((2 << shift) - 1) : 0; }
// Celdas de la imagen desenfocada que necesitan los pixeles r.
inline Range blurred_cells(Range r, int shift) noexcept {
 return {cell_of(r.a, shift), cell_of(r.b - 1, shift) + (shift ? 2 : 1)};
}
// Celdas del nivel de mas detalle que leen las celdas r de un nivel.
inline Range halved_input(Range r) noexcept { return {2 * r.a - 1, 2 * r.b + 1}; }
// Pixeles, sin acotar a la superficie, que lee un grupo para dar los pixeles r.
inline Range group_input(const Group& g, Range r) noexcept {
 if (!g.blurred) return r;
 Range c = blurred_cells(r, g.blur.shift);
 c.a -= g.blur.radius;
 c.b += g.blur.radius;
 for (int k = 0; k < g.blur.shift; ++k) c = halved_input(c);
 return c;
}
inline Range clamp_range(Range r, int size) noexcept {
 const auto c = [size](int v) { return v < 0 ? 0 : v > size ? size : v; };
 return {c(r.a), c(r.b)};
}
// Pixeles de la superficie de los que depende el resultado en la caja `out`
// (dentro de la superficie): la zona que un repintado parcial tiene que
// repintar entera si la toca.
inline Box read_box(const Plan& p, Box out, int width, int height) noexcept {
 Range x{out.l, out.r}, y{out.t, out.b};
 for (int k = p.group_count - 1; k >= 0; --k) {
  x = clamp_range(group_input(p.groups[std::size_t(k)], x), width);
  y = clamp_range(group_input(p.groups[std::size_t(k)], y), height);
 }
 return {x.a, y.a, x.b, y.b};
}

// ---- De quien es el grupo de opacidad abierto --------------------------------
// Un elemento con opacity y backdrop-filter pinta su filtro dentro de su propio
// grupo, y su fondo es lo que hay debajo del grupo. En el grupo de un antepasado,
// que en CSS es la raiz del fondo, solo se filtra lo pintado dentro. El motor no
// lo dice, pero se ve en la lista: el grupo es el del elemento si antes del
// filtro solo trae sombras de su misma caja. Se le cuentan las ordenes en orden.
class GroupStart {
public:
 void begin() noexcept { own_ = true; shadow_ = false; }  // se abre un grupo
 void other() noexcept { own_ = false; }                  // cualquier dibujo, o un cierre
 void shadow(double x, double y, double w, double h) noexcept {
  if (shadow_ && !same(x, y, w, h)) own_ = false;
  shadow_ = true;
  box_[0] = x; box_[1] = y; box_[2] = w; box_[3] = h;
 }
 // Para el filtro de esta caja; y el mismo ya es un dibujo.
 bool filter(double x, double y, double w, double h) noexcept {
  const bool below = own_ && (!shadow_ || same(x, y, w, h));
  own_ = false;
  return below;
 }
private:
 bool same(double x, double y, double w, double h) const noexcept { return box_[0] == x && box_[1] == y && box_[2] == w && box_[3] == h; }
 bool own_{}, shadow_{};
 double box_[4]{};
};

} // namespace aether::rendering::filters
